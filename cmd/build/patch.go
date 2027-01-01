package main

import (
	"bytes"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
)

const (
	updatePage   = "wled00/data/update.htm"
	versionToken = "CHARMY_VERSION"

	// Where the page looks for builds, as the patch has it.
	buildsURL = "https://raw.githubusercontent.com/emmaly/charmywled-source/firmware/"
)

// plainURL is an address that can stand in the page's code as it is.
var plainURL = regexp.MustCompile(`^https?://[\w.:/-]+/$`)

// patchWLED makes WLED's update page offer Charmy's builds, and tells it which
// version it is in. With builds, it looks there and not at our releases, for a
// trial. It fails when WLED's page is not the one the patch is for.
func patchWLED(root, wled, version, builds string) error {
	if builds != "" && !plainURL.MatchString(builds) {
		return fmt.Errorf("%q is not an address such as http://192.168.1.2:8000/", builds)
	}
	patch, err := filepath.Abs(filepath.Join(root, "build/wled.patch"))
	if err != nil {
		return err
	}
	if out, err := exec.Command("git", "-C", wled, "apply", patch).CombinedOutput(); err != nil {
		return fmt.Errorf("git apply: %w\n%s", err, out)
	}
	file := filepath.Join(wled, updatePage)
	b, err := os.ReadFile(file)
	if err != nil {
		return err
	}
	if n := bytes.Count(b, []byte(versionToken)); n != 1 {
		return fmt.Errorf("%s has %s %d times, not once", updatePage, versionToken, n)
	}
	b = bytes.Replace(b, []byte(versionToken), []byte(version), 1)
	if n := bytes.Count(b, []byte(buildsURL)); n != 1 {
		return fmt.Errorf("%s has %s %d times, not once", updatePage, buildsURL, n)
	}
	if builds != "" {
		b = bytes.Replace(b, []byte(buildsURL), []byte(builds), 1)
	}
	return os.WriteFile(file, b, 0o644)
}
