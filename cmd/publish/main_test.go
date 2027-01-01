package main

import (
	"bytes"
	"compress/gzip"
	"encoding/binary"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

const distName = "charmywled_16.0.1_esp32c3dev.bin"

// image is a made-up firmware image, laid out as wled_metadata.h says.
func image(release, version string) []byte {
	return imageWith(release, version, `const installed="`+version+`",builds="`+builds+`";`)
}

// imageWith has the given text in the middle of its zipped update page.
func imageWith(release, version, page string) []byte {
	var z bytes.Buffer
	w := gzip.NewWriter(&z)
	w.Write([]byte("<html>" + page + "</html>"))
	w.Close()
	b := append([]byte("\xe9 code \x00"+version+"\x00"), "\x1f\x8b\x08 not a page, STSW not the metadata"...)
	b = append(b, z.Bytes()...)
	b = binary.LittleEndian.AppendUint32(b, 0x57535453)
	b = binary.LittleEndian.AppendUint32(b, 1)
	b = append(b, pad("16.0.1")...)
	b = append(b, pad(release)...)
	hash := uint32(5381)
	for _, c := range []byte(release) {
		hash = hash*33 + uint32(c)
	}
	b = binary.LittleEndian.AppendUint32(b, hash)
	return append(b, 0, 15, 2, 'x')
}

func pad(s string) []byte { return append([]byte(s), make([]byte, 48-len(s))...) }

// checkout is an empty git checkout on the given branch.
func checkout(t *testing.T, branch string) string {
	t.Helper()
	dir := t.TempDir()
	if err := exec.Command("git", "init", "-q", "-b", branch, dir).Run(); err != nil {
		t.Fatal(err)
	}
	return dir
}

// files lists what is in dir, other than git's own.
func files(t *testing.T, dir string) string {
	t.Helper()
	var all []string
	err := filepath.WalkDir(dir, func(p string, d os.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if d.Name() == ".git" {
			return filepath.SkipDir
		}
		all = append(all, strings.TrimPrefix(p, dir))
		if !d.IsDir() {
			b, err := os.ReadFile(p)
			if err != nil {
				return err
			}
			all = append(all, string(b))
		}
		return nil
	})
	if err != nil {
		t.Fatal(err)
	}
	return strings.Join(all, "\n")
}

func TestReleaseName(t *testing.T) {
	b := image("ESP32-C3", "0.4.0")
	if r, err := releaseName(b); err != nil || r != "ESP32-C3" {
		t.Errorf("%q, %v", r, err)
	}
	if r, err := releaseName(bytes.Replace(b, []byte("ESP32-C3"), []byte("ESP32-S3"), 1)); err == nil {
		t.Errorf("a wrong hash gave %q", r)
	}
	if r, err := releaseName(b[:len(b)-20]); err == nil {
		t.Errorf("a cut image gave %q", r)
	}
}

func TestPublish(t *testing.T) {
	dir := checkout(t, "firmware")
	var size int
	for _, v := range []string{"0.9.0", "0.10.0"} {
		b := image("ESP32-C3", v)
		size = len(b)
		if err := publish(b, distName, v, dir); err != nil {
			t.Fatal(err)
		}
		got, err := os.ReadFile(filepath.Join(dir, v, "charmywled_"+v+"_ESP32-C3.bin"))
		if err != nil || !bytes.Equal(got, b) {
			t.Errorf("%s: %d bytes, %v", v, len(got), err)
		}
	}
	got, err := os.ReadFile(filepath.Join(dir, "latest.json"))
	want := fmt.Sprintf(`{"version":"0.10.0","files":{"ESP32-C3":{"path":"0.10.0/charmywled_0.10.0_ESP32-C3.bin","size":%d}}}`+"\n", size)
	if err != nil || string(got) != want {
		t.Errorf("latest.json: %s, %v, want %s", got, err, want)
	}
}

func TestPublishRefuses(t *testing.T) {
	c3 := image("ESP32-C3", "0.4.0")
	for name, c := range map[string]struct {
		bin           []byte
		name, version string
		branch        string
	}{
		"dev build":               {c3, "charmywled_16.0.1_esp32c3dev_dev.bin", "0.4.0", "firmware"},
		"other name":              {c3, "firmware.bin", "0.4.0", "firmware"},
		"untested chip":           {image("ESP32", "0.4.0"), distName, "0.4.0", "firmware"},
		"same version":            {image("ESP32-C3", "0.3.0"), distName, "0.3.0", "firmware"},
		"older version":           {image("ESP32-C3", "0.2.0"), distName, "0.2.0", "firmware"},
		"wrong version":           {c3, distName, "0.5.0", "firmware"},
		"no update page":          {imageWith("ESP32-C3", "0.4.0", "WLED's own"), distName, "0.4.0", "firmware"},
		"page of another version": {imageWith("ESP32-C3", "0.4.0", `const installed="0.3.9",builds="`+builds+`";`), distName, "0.4.0", "firmware"},
		"too large":               {append(bytes.Clone(c3), make([]byte, 1572865-len(c3))...), distName, "0.4.0", "firmware"},
		"other branch":            {c3, distName, "0.4.0", "main"},
	} {
		dir := checkout(t, c.branch)
		if err := os.WriteFile(filepath.Join(dir, "latest.json"), []byte(`{"version":"0.3.0","files":{}}`), 0o644); err != nil {
			t.Fatal(err)
		}
		before := files(t, dir)
		if err := publish(c.bin, c.name, c.version, dir); err == nil {
			t.Errorf("%s: published", name)
		}
		if after := files(t, dir); after != before {
			t.Errorf("%s: the checkout changed", name)
		}
	}
	// A folder of that version, though latest.json does not name it.
	dir := checkout(t, "firmware")
	if err := os.Mkdir(filepath.Join(dir, "0.4.0"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := publish(c3, distName, "0.4.0", dir); err == nil {
		t.Error("published over a version that is there")
	}
	if err := publish(c3, distName, "0.4.0", t.TempDir()); err == nil {
		t.Error("published outside a git checkout")
	}
}
