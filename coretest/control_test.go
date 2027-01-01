package coretest

import (
	"fmt"
	"os"
	"path/filepath"
	"reflect"
	"strings"
	"testing"
)

func TestHello(t *testing.T) {
	got, want := object(t, call(t, "hello", "")), object(t, fixture(t, "wire/hello.json"))
	can := func(m map[string]any) map[any]bool {
		set := map[any]bool{}
		for _, k := range m["can"].([]any) {
			set[k] = true
		}
		delete(m, "can")
		return set
	}
	a, b := can(got), can(want)
	if !reflect.DeepEqual(a, b) {
		t.Errorf("can %v, want %v", a, b)
	}
	if !reflect.DeepEqual(got, want) {
		t.Errorf("got %v, want %v", got, want)
	}
}

// Each row allows its own operations and no others.
func TestAllowed(t *testing.T) {
	const power, color, strobe, presets = 1, 2, 4, 8
	needs := map[string]int{"on": power, "off": power, "toggle": power, "bri": power, "color": color, "fx": color, "pal": color, "flash": color, "preset": presets}
	files, err := filepath.Glob("../testdata/wire/command_*.json")
	if err != nil || len(files) < 9 {
		t.Fatal(err, files)
	}
	seen := map[string]bool{}
	for _, f := range files {
		b, err := os.ReadFile(f)
		if err != nil {
			t.Fatal(err)
		}
		op := object(t, string(b))["op"].(string)
		seen[op] = true
		for rows := range 64 {
			want := op + ":not_allowed"
			if rows&needs[op] != 0 {
				want = op + ":"
			}
			if got := call(t, "allowed", string(b), fmt.Sprint(rows)); got != want {
				t.Errorf("%s with rows %06b: %q, want %q", f, rows, got, want)
			}
		}
	}
	if len(seen) != len(needs) {
		t.Errorf("tried %v", seen)
	}
	strobes := strings.Fields(call(t, "strobes", ""))
	if len(strobes) != 15 {
		t.Errorf("strobing effects: %v", strobes)
	}
	for _, id := range strobes {
		in := `{"type":"command","id":"a","op":"fx","ttl":3000,"fx":` + id + `}`
		for rows, want := range map[int]string{color: "fx:not_allowed", strobe: "fx:not_allowed", color | strobe: "fx:"} {
			if got := call(t, "allowed", in, fmt.Sprint(rows)); got != want {
				t.Errorf("effect %s with rows %b: %q, want %q", id, rows, got, want)
			}
		}
	}
}

func TestControlParts(t *testing.T) {
	for _, c := range []struct {
		name string
		args []string
		want string
	}{
		{"bright", []string{"1", "200"}, "3 3"},
		{"bright", []string{"50", "100"}, "128 100"},
		{"bright", []string{"100", "255"}, "255 255"},
		{"bright", []string{"0", "9"}, "0 0"},
		{"bucket", []string{"5", "3", "0", "0", "0", "0", "199", "200", "201"}, "yyynnyn"},
		{"bucket", []string{"5", "3", "4294967200", "4294967200", "4294967200", "4294967200", "104"}, "yyyny"}, // the clock wraps
		{"bucket", []string{"5", "2", "0", "0", "4000000000", "4000000000", "4000000000"}, "yyyyn"},
		{"ring", []string{"-", "1", "2", "3", "4", "-", "5", "-", "6", "7"}, "empty full 1 2 full [3][5][6]"},
		{"flash", []string{"5", "10:500", "509", "510", "511"}, "nnyy"},
		{"flash", []string{"0:3000", "1000:500", "1600", "2999", "3000"}, "nny"}, // a shorter one does not cut the first
		{"flash", []string{"0:500", "400:500", "500", "899", "900"}, "nny"},
		{"flash", []string{"4294967000:500", "4294967200", "203", "204"}, "nny"},
	} {
		if got := call(t, c.name, "", c.args...); got != c.want {
			t.Errorf("%s %v: got %q, want %q", c.name, c.args, got, c.want)
		}
	}
}
