package main

import (
	"os"
	"regexp"
	"strings"
	"testing"
)

// Every pin in the code must be in the register, so a bump cannot land without
// its review.
func TestRegister(t *testing.T) {
	read := func(name string) string {
		b, err := os.ReadFile(name)
		if err != nil {
			t.Fatal(err)
		}
		return string(b)
	}
	register := read("../../DEPENDENCIES.md")
	from := regexp.MustCompile(`(?m)^FROM \S+@(sha256:[0-9a-f]{64})$`).FindAllStringSubmatch(read("../../build/Containerfile"), -1)
	pio := regexp.MustCompile(`(?m)^(platformio)==(\S+) `).FindStringSubmatch(read("../../build/requirements.txt"))
	if len(from) != 1 || pio == nil {
		t.Fatal("cannot read the pins in build/")
	}
	for _, pin := range []string{wledCommit, "v" + wledTag, bearSHA256, bearURL, from[0][1], "platformio " + pio[2]} {
		if !strings.Contains(register, pin) {
			t.Errorf("DEPENDENCIES.md has no entry with %s", pin)
		}
	}
	for line := range strings.Lines(read("../../build/requirements.txt")) {
		if !regexp.MustCompile(`^[\w.-]+==[\w.]+ --hash=sha256:[0-9a-f]{64}\n$`).MatchString(line) {
			t.Errorf("not pinned by version and hash: %q", line)
		}
	}
	if b, err := os.ReadFile("../../go.sum"); err == nil {
		t.Errorf("a Go module was added (%d bytes of go.sum); give each one an entry and a check here", len(b))
	}
}
