// Command build makes WLED firmware with the Charmy usermod in it.
//
//	go run ./cmd/build                  the ESP32-C3 build, into dist/
//	go run ./cmd/build -env esp32dev    another of WLED's own builds
//	go run ./cmd/build -dev ca.pem      also trusts a test server; marked dev
//	go run ./cmd/build -builds http://192.168.1.2:8000/   looks there for updates; marked dev
//
// What it fetches is pinned below and in build/, and kept in the user's cache.
// It needs git and podman.
package main

import (
	"archive/tar"
	"bytes"
	"compress/gzip"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"flag"
	"fmt"
	"io"
	"log"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
	"syscall"
	"time"

	"github.com/emmaly/charmywled/internal/version"
)

const (
	wledRepo   = "https://github.com/wled/WLED.git"
	wledTag    = "16.0.1"
	wledCommit = "29b389df1c1aaec6ff53aea742d17063b985906c"

	bearURL    = "https://www.bearssl.org/bearssl-0.6.tar.gz"
	bearSHA256 = "6705bba1714961b41a728dfc5debbe348d2966c117649392f8c8139efc83ff14"
)

// PlatformIO reads this beside BearSSL's own files.
const bearLibrary = `{ "name": "bearssl", "version": "0.6.0", "build": { "srcDir": "src", "includeDir": "inc", "srcFilter": "+<**/*.c>", "flags": "-Iinc -Isrc -w" } }
`

const override = `; Written by charmywled's cmd/build.
[platformio]
default_envs = charmy
[env:charmy]
extends = env:%[1]s
custom_usermods = ${env:%[1]s.custom_usermods}
  charmy = symlink:///usermod
lib_deps = ${env:%[1]s.lib_deps}
  symlink:///bearssl
build_flags = ${env:%[1]s.build_flags} -I/bearssl/inc
`

func main() {
	log.SetFlags(0)
	env := flag.String("env", "esp32c3dev", "the WLED build to add Charmy to")
	dev := flag.String("dev", "", "PEM file of a test authority to trust as well")
	builds := flag.String("builds", "", "where the update page looks, for a trial (default: our releases)")
	flag.Parse()
	if flag.NArg() > 0 || !regexp.MustCompile(`^\w+$`).MatchString(*env) {
		flag.Usage()
		os.Exit(2)
	}
	if err := build(*env, *dev, *builds); err != nil {
		log.Fatal(err)
	}
}

func build(env, dev, builds string) error {
	root, err := moduleRoot()
	if err != nil {
		return err
	}
	cache, err := os.UserCacheDir()
	if err != nil {
		return err
	}
	cache = filepath.Join(cache, "charmywled")
	// Builds share the cache, so they take turns.
	if err := os.MkdirAll(cache, 0o755); err != nil {
		return err
	}
	lock, err := os.Create(filepath.Join(cache, "lock"))
	if err != nil {
		return err
	}
	defer lock.Close()
	if err := syscall.Flock(int(lock.Fd()), syscall.LOCK_EX); err != nil {
		return err
	}
	wled, err := fetchWLED(cache)
	if err != nil {
		return fmt.Errorf("fetching WLED: %w", err)
	}
	ver, err := version.Usermod(root)
	if err != nil {
		return fmt.Errorf("reading the version: %w", err)
	}
	if err := patchWLED(root, wled, ver, builds); err != nil {
		return fmt.Errorf("changing the update page of WLED: %w", err)
	}
	bear, err := fetchBearSSL(cache)
	if err != nil {
		return fmt.Errorf("fetching BearSSL: %w", err)
	}
	usermod := filepath.Join(cache, "usermod")
	if err := os.RemoveAll(usermod); err != nil {
		return err
	}
	if err := os.CopyFS(usermod, os.DirFS(filepath.Join(root, "usermod"))); err != nil {
		return err
	}
	if dev != "" {
		if dev, err = filepath.Abs(dev); err != nil {
			return err
		}
		if err := devAnchors(root, usermod, dev); err != nil {
			return fmt.Errorf("adding the test authority: %w", err)
		}
	}
	if err := os.WriteFile(filepath.Join(wled, "platformio_override.ini"), fmt.Appendf(nil, override, env), 0o644); err != nil {
		return err
	}
	image, err := buildImage(filepath.Join(root, "build"))
	if err != nil {
		return fmt.Errorf("building the container image: %w", err)
	}
	pio := filepath.Join(cache, "pio")
	if err := os.MkdirAll(pio, 0o755); err != nil {
		return err
	}
	if err := run(root, "podman", "run", "--rm", "--security-opt", "label=disable",
		"-v", wled+":/wled", "-v", pio+":/piohome", "-v", usermod+":/usermod:ro", "-v", bear+":/bearssl:ro",
		image, "pio", "run", "-e", "charmy"); err != nil {
		return err
	}
	bin, err := os.ReadFile(filepath.Join(wled, ".pio/build/charmy/firmware.bin"))
	if err != nil {
		return err
	}
	name := "charmywled_" + wledTag + "_" + env
	if dev != "" || builds != "" {
		name += "_dev"
	}
	out := filepath.Join(root, "dist", name+".bin")
	if err := os.MkdirAll(filepath.Dir(out), 0o755); err != nil {
		return err
	}
	if err := os.WriteFile(out, bin, 0o644); err != nil {
		return err
	}
	fmt.Printf("%s: %d bytes, SHA-256 %x\n", out, len(bin), sha256.Sum256(bin))
	return nil
}

func moduleRoot() (string, error) {
	out, err := exec.Command("go", "env", "GOMOD").Output()
	mod := strings.TrimSpace(string(out))
	if err != nil || filepath.Base(mod) != "go.mod" {
		return "", errors.New("run this inside the charmywled repository")
	}
	return filepath.Dir(mod), nil
}

func run(dir, name string, args ...string) error {
	c := exec.Command(name, args...)
	c.Dir, c.Stdout, c.Stderr = dir, os.Stdout, os.Stderr
	if err := c.Run(); err != nil {
		return fmt.Errorf("%s: %w", name, err)
	}
	return nil
}

// fetchWLED checks out the pinned commit, which git verifies by its hash, and
// undoes any change to it that an earlier build or a person made.
func fetchWLED(cache string) (string, error) {
	dir := filepath.Join(cache, "wled-"+wledTag)
	if _, err := os.Stat(filepath.Join(dir, ".git")); err != nil {
		if err := os.MkdirAll(dir, 0o755); err != nil {
			return "", err
		}
		if err := run(dir, "git", "init", "-q"); err != nil {
			return "", err
		}
	}
	if exec.Command("git", "-C", dir, "cat-file", "-e", wledCommit+"^{commit}").Run() != nil {
		if err := run(dir, "git", "fetch", "-q", "--depth", "1", wledRepo, wledCommit); err != nil {
			return "", err
		}
	}
	if err := run(dir, "git", "-c", "advice.detachedHead=false", "checkout", "-q", "-f", wledCommit); err != nil {
		return "", err
	}
	return dir, run(dir, "git", "clean", "-q", "-fdx", "-e", ".pio", "-e", "node_modules")
}

func fetchBearSSL(cache string) (string, error) {
	dir := filepath.Join(cache, "bearssl-0.6")
	if _, err := os.Stat(filepath.Join(dir, "library.json")); err == nil {
		return dir, nil
	}
	client := http.Client{Timeout: 2 * time.Minute}
	r, err := client.Get(bearURL)
	if err != nil {
		return "", err
	}
	defer r.Body.Close()
	b, err := io.ReadAll(io.LimitReader(r.Body, 8<<20))
	if err != nil {
		return "", err
	}
	if sum := sha256.Sum256(b); r.StatusCode != http.StatusOK || hex.EncodeToString(sum[:]) != bearSHA256 {
		return "", fmt.Errorf("%s: HTTP %d, SHA-256 %x, want %s", bearURL, r.StatusCode, sum, bearSHA256)
	}
	if err := unpack(b, dir); err != nil {
		return "", err
	}
	// Written last, so a folder that has it is whole.
	return dir, os.WriteFile(filepath.Join(dir, "library.json"), []byte(bearLibrary), 0o644)
}

// unpack writes a tarball's inc and src folders to dir, without its top folder.
func unpack(b []byte, dir string) error {
	z, err := gzip.NewReader(bytes.NewReader(b))
	if err != nil {
		return err
	}
	for t := tar.NewReader(z); ; {
		h, err := t.Next()
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
		_, name, _ := strings.Cut(h.Name, "/")
		if h.Typeflag != tar.TypeReg || !filepath.IsLocal(name) ||
			!strings.HasPrefix(name, "inc/") && !strings.HasPrefix(name, "src/") && name != "LICENSE.txt" {
			continue
		}
		to := filepath.Join(dir, name)
		if err := os.MkdirAll(filepath.Dir(to), 0o755); err != nil {
			return err
		}
		body, err := io.ReadAll(t)
		if err != nil {
			return err
		}
		if err := os.WriteFile(to, body, 0o644); err != nil {
			return err
		}
	}
}

func devAnchors(root, usermod, ca string) error {
	c := exec.Command("go", "run", "./cmd/anchors", "-dev", ca)
	c.Dir, c.Stderr = root, os.Stderr
	b, err := c.Output()
	if err != nil {
		return err
	}
	return os.WriteFile(filepath.Join(usermod, "anchors.cpp"), b, 0o644)
}

// buildImage names the image by what it is made from, and makes it when there
// is none by that name.
func buildImage(dir string) (string, error) {
	h := sha256.New()
	for _, f := range []string{"Containerfile", "requirements.txt"} {
		b, err := os.ReadFile(filepath.Join(dir, f))
		if err != nil {
			return "", err
		}
		h.Write(b)
	}
	image := fmt.Sprintf("localhost/charmywled-pio:%x", h.Sum(nil)[:8])
	if exec.Command("podman", "image", "exists", image).Run() == nil {
		return image, nil
	}
	return image, run(dir, "podman", "build", "-t", image, "-f", "Containerfile", ".")
}
