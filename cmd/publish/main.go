// Command publish puts a tested build where lights look for updates: a checkout
// of the firmware branch of emmaly/charmywled-source.
//
//	go run ./cmd/publish -to ../charmywled-firmware dist/charmywled_16.0.1_esp32c3dev.bin
//
// It pushes nothing. Every light offers what is pushed there to its owner.
package main

import (
	"bytes"
	"compress/gzip"
	"crypto/sha256"
	"encoding/binary"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"io/fs"
	"log"
	"os"
	"os/exec"
	"path"
	"path/filepath"
	"regexp"
	"slices"
	"strconv"
	"strings"

	"github.com/emmaly/charmywled/internal/version"
)

const (
	branch  = "firmware"
	maxSize = 1572864 // the ESP32-C3's firmware slot

	// Where the update page looks for builds (build/wled.patch).
	builds = "https://raw.githubusercontent.com/emmaly/charmywled-source/firmware/"
)

// tested holds the builds that have run on a real light, by the name WLED gives them.
var tested = []string{"ESP32-C3"}

// built is a name that cmd/build gives. A build that trusts a test server ends in _dev.
var built = regexp.MustCompile(`^charmywled_[\d.]+_\w+\.bin$`)

// latest is latest.json, which WLED's update page reads (build/wled.patch).
type latest struct {
	Version string          `json:"version"`
	Files   map[string]file `json:"files"` // by the name WLED gives the build
}

type file struct {
	Path string `json:"path"`
	Size int    `json:"size"`
}

func main() {
	log.SetFlags(0)
	to := flag.String("to", "", "checkout of the firmware branch")
	flag.Parse()
	if *to == "" || flag.NArg() != 1 {
		flag.Usage()
		os.Exit(2)
	}
	v, err := version.Usermod(".")
	if err != nil {
		log.Fatalf("reading the version, from the top folder of charmywled: %v", err)
	}
	bin, err := os.ReadFile(flag.Arg(0))
	if err != nil {
		log.Fatal(err)
	}
	if err := publish(bin, filepath.Base(flag.Arg(0)), v, *to); err != nil {
		log.Fatal(err)
	}
	fmt.Printf("%s is in %s, SHA-256 %x. To offer it to every light:\n\n", v, *to, sha256.Sum256(bin))
	fmt.Printf("  git -C %[1]q add -A && git -C %[1]q commit -m %[2]q && git -C %[1]q push\n", *to, "Charmy for WLED "+v)
}

// publish adds the build, named as in dist, to the checkout. latest.json comes
// last, so it never names a file that is not there.
func publish(bin []byte, name, version, to string) error {
	if !built.MatchString(name) || strings.HasSuffix(name, "_dev.bin") {
		return fmt.Errorf("%s is not a build for others: want charmywled_<WLED version>_<build>.bin, and no _dev", name)
	}
	if len(bin) > maxSize {
		return fmt.Errorf("%s is %d bytes, and a light has room for %d", name, len(bin), maxSize)
	}
	if !bytes.Contains(bin, []byte("\x00"+version+"\x00")) {
		return fmt.Errorf("%s does not hold version %s; build it again", name, version)
	}
	release, err := releaseName(bin)
	if err != nil {
		return fmt.Errorf("%s: %w", name, err)
	}
	if !slices.Contains(tested, release) {
		return fmt.Errorf("%s is for %s, which is not tested on a light", name, release)
	}
	if !hasUpdatePage(bin, version) {
		return fmt.Errorf("%s has no update page of version %s, so a light with it could not update again; build it again", name, version)
	}
	on, err := exec.Command("git", "-C", to, "symbolic-ref", "--short", "HEAD").Output()
	if err != nil {
		return fmt.Errorf("%s is not a git checkout: %w", to, err)
	}
	if b := strings.TrimSpace(string(on)); b != branch {
		return fmt.Errorf("%s is on branch %s, not %s", to, b, branch)
	}
	index := filepath.Join(to, "latest.json")
	switch b, err := os.ReadFile(index); {
	case err == nil:
		var now latest
		if err := json.Unmarshal(b, &now); err != nil {
			return fmt.Errorf("latest.json: %w", err)
		}
		if newer, err := after(version, now.Version); err != nil {
			return err
		} else if !newer {
			return fmt.Errorf("%s is not newer than %s, which is offered now", version, now.Version)
		}
	case !errors.Is(err, fs.ErrNotExist):
		return err
	}

	// Mkdir fails when the version is there. What was published never changes.
	if err := os.Mkdir(filepath.Join(to, version), 0o755); err != nil {
		return err
	}
	at := path.Join(version, "charmywled_"+version+"_"+release+".bin")
	if err := os.WriteFile(filepath.Join(to, at), bin, 0o644); err != nil {
		return err
	}
	b, err := json.Marshal(latest{Version: version, Files: map[string]file{release: {at, len(bin)}}})
	if err != nil {
		return err
	}
	return os.WriteFile(index, append(b, '\n'), 0o644)
}

// after says whether version a is newer than b.
func after(a, b string) (bool, error) {
	var n [2][]int
	for i, v := range []string{a, b} {
		for _, p := range strings.Split(v, ".") {
			d, err := strconv.Atoi(p)
			if err != nil {
				return false, fmt.Errorf("version %q: %w", v, err)
			}
			n[i] = append(n[i], d)
		}
	}
	return slices.Compare(n[0], n[1]) > 0, nil
}

// releaseName gives the name of the WLED build in an image. It finds WLED's
// description of itself as WLED does before it installs one (wled_metadata.h):
// magic, layout version, WLED version [48], name [48], and the name's hash.
func releaseName(bin []byte) (string, error) {
	magic := binary.LittleEndian.AppendUint32(nil, 0x57535453)
	const nameAt, hashAt, size = 56, 104, 111
	for at := 0; ; at++ {
		i := bytes.Index(bin[at:], magic)
		if i < 0 || at+i+size > len(bin) {
			return "", errors.New("no WLED description in this image")
		}
		at += i
		name, _, ended := bytes.Cut(bin[at+nameAt:at+hashAt], []byte{0})
		hash := uint32(5381)
		for _, c := range name {
			hash = hash*33 + uint32(c)
		}
		if ended && hash == binary.LittleEndian.Uint32(bin[at+hashAt:]) {
			return string(name), nil
		}
	}
}

// hasUpdatePage says whether an image holds the update page that cmd/build
// makes, for this version. WLED keeps each page zipped.
func hasUpdatePage(bin []byte, version string) bool {
	for part := range bytes.SplitSeq(bin, []byte("\x1f\x8b\x08")) {
		z, err := gzip.NewReader(io.MultiReader(strings.NewReader("\x1f\x8b\x08"), bytes.NewReader(part)))
		if err != nil {
			continue
		}
		z.Multistream(false)
		page, err := io.ReadAll(io.LimitReader(z, 1<<20))
		if err == nil && bytes.Contains(page, []byte(builds)) && bytes.Contains(page, []byte(`installed="`+version+`"`)) {
			return true
		}
	}
	return false
}
