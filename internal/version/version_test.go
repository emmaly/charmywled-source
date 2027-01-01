package version

import (
	"os"
	"path/filepath"
	"testing"
)

func TestUsermod(t *testing.T) {
	if v, err := Usermod("../.."); err != nil || v != "0.4.0" {
		t.Errorf("this tree: %q, %v", v, err)
	}
	for name, c := range map[string]struct{ code, lib, want string }{
		"same":       {"1.2.3", "1.2.3", "1.2.3"},
		"differ":     {"0.4.0", "0.3.0", ""},
		"not N.N.N":  {"0.4.0-rc1", "0.4.0-rc1", ""},
		"no version": {"", "", ""},
	} {
		root := t.TempDir()
		dir := filepath.Join(root, "usermod")
		if err := os.Mkdir(dir, 0o755); err != nil {
			t.Fatal(err)
		}
		for file, text := range map[string]string{
			"agent.cpp":    "const char kVersion[] = \"" + c.code + "\";\n",
			"library.json": `{"name":"charmy","version":"` + c.lib + `"}`,
		} {
			if err := os.WriteFile(filepath.Join(dir, file), []byte(text), 0o644); err != nil {
				t.Fatal(err)
			}
		}
		if v, err := Usermod(root); v != c.want || (err == nil) != (c.want != "") {
			t.Errorf("%s: %q, %v, want %q", name, v, err, c.want)
		}
	}
}
