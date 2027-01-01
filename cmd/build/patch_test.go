package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

// wledFile reads a file of the pinned WLED from the cache that a build fills.
func wledFile(t *testing.T, name string) []byte {
	t.Helper()
	cache, err := os.UserCacheDir()
	if err != nil {
		t.Fatal(err)
	}
	dir := filepath.Join(cache, "charmywled", "wled-"+wledTag)
	b, err := exec.Command("git", "-C", dir, "show", wledCommit+":"+name).Output()
	if err != nil {
		t.Skip("no WLED in the cache; run cmd/build once")
	}
	return b
}

// wledCheckout is a folder with WLED's update page in it, as cmd/build finds it.
func wledCheckout(t *testing.T) string {
	t.Helper()
	page := wledFile(t, updatePage)
	dir := t.TempDir()
	if err := exec.Command("git", "init", "-q", dir).Run(); err != nil {
		t.Fatal(err)
	}
	if err := os.MkdirAll(filepath.Dir(filepath.Join(dir, updatePage)), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, updatePage), page, 0o644); err != nil {
		t.Fatal(err)
	}
	return dir
}

func TestPatch(t *testing.T) {
	dir := wledCheckout(t)
	if err := patchWLED("../..", dir, "7.8.9", ""); err != nil {
		t.Fatal(err)
	}
	b, err := os.ReadFile(filepath.Join(dir, updatePage))
	if err != nil {
		t.Fatal(err)
	}
	if n := strings.Count(string(b), "7.8.9"); n != 1 {
		t.Errorf("the version is in the page %d times", n)
	}
	for _, s := range []string{versionToken, "api.github.com", "img.shields.io", "download.wled.me"} {
		if strings.Contains(string(b), s) {
			t.Errorf("the page still has %s", s)
		}
	}
}

// A new WLED can move what the patch changes. Then there must be no image.
func TestPatchMoved(t *testing.T) {
	dir := wledCheckout(t)
	file := filepath.Join(dir, updatePage)
	b, err := os.ReadFile(file)
	if err != nil {
		t.Fatal(err)
	}
	moved := strings.Replace(string(b), "Installed version: <span", "Installed: <span", 1)
	if moved == string(b) {
		t.Fatal("WLED's page has no such line")
	}
	if err := os.WriteFile(file, []byte(moved), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := patchWLED("../..", dir, "7.8.9", ""); err == nil {
		t.Error("the patch went onto a page it was not made for")
	}
}

// A trial looks for builds on another server.
func TestPatchBuilds(t *testing.T) {
	const url = "http://192.168.1.2:8000/"
	for given, want := range map[string]string{"": buildsURL, url: url} {
		dir := wledCheckout(t)
		if err := patchWLED("../..", dir, "7.8.9", given); err != nil {
			t.Fatal(err)
		}
		b, err := os.ReadFile(filepath.Join(dir, updatePage))
		if err != nil {
			t.Fatal(err)
		}
		if !strings.Contains(string(b), `builds = "`+want+`"`) || (want == url && strings.Contains(string(b), buildsURL)) {
			t.Errorf("%q: the page does not look at %s", given, want)
		}
	}
	for _, bad := range []string{`http://x/";alert(1)//`, "http://192.168.1.2:8000", "ftp://x/"} {
		if err := patchWLED("../..", wledCheckout(t), "7.8.9", bad); err == nil {
			t.Errorf("%s was accepted", bad)
		}
	}
}
