// Package version reads which version of the usermod this tree holds.
package version

import (
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
)

var inCode = regexp.MustCompile(`(?m)^const char kVersion\[\] = "(\d+\.\d+\.\d+)";$`)

// Usermod gives the usermod's version. Its code and its library.json each name
// one, and they must agree.
func Usermod(root string) (string, error) {
	code, err := os.ReadFile(filepath.Join(root, "usermod/agent.cpp"))
	if err != nil {
		return "", err
	}
	m := inCode.FindSubmatch(code)
	if m == nil {
		return "", errors.New("usermod/agent.cpp has no kVersion such as 1.2.3")
	}
	b, err := os.ReadFile(filepath.Join(root, "usermod/library.json"))
	if err != nil {
		return "", err
	}
	var lib struct{ Version string }
	if err := json.Unmarshal(b, &lib); err != nil {
		return "", fmt.Errorf("usermod/library.json: %w", err)
	}
	if lib.Version != string(m[1]) {
		return "", fmt.Errorf("usermod/library.json says %s, and usermod/agent.cpp %s", lib.Version, m[1])
	}
	return lib.Version, nil
}
