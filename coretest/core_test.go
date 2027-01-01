// Package coretest runs the usermod's plain C++ against CharmCrafterLite's
// wire fixtures, built with the address and undefined behavior sanitizers.
package coretest

import (
	"encoding/json"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"reflect"
	"strings"
	"testing"
	"unicode/utf8"
)

var driver string

func TestMain(m *testing.M) {
	dir, err := os.MkdirTemp("", "coretest")
	if err != nil {
		panic(err)
	}
	driver = filepath.Join(dir, "driver")
	src, _ := filepath.Glob("../usermod/core/*.cpp")
	args := append([]string{"-std=c++17", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
		"-fno-sanitize-recover=all", "-fno-exceptions", "-o", driver, "driver/driver.cpp"}, src...)
	if out, err := exec.Command("g++", args...).CombinedOutput(); err != nil {
		fmt.Printf("%s\n%v\n", out, err)
		os.Exit(1)
	}
	code := m.Run()
	os.RemoveAll(dir)
	os.Exit(code)
}

func call(t *testing.T, name, in string, args ...string) string {
	t.Helper()
	c := exec.Command(driver, append([]string{name}, args...)...)
	c.Stdin = strings.NewReader(in)
	var errs strings.Builder
	c.Stderr = &errs
	out, err := c.Output()
	if err != nil {
		t.Fatalf("%s: %v\n%s", name, err, errs.String())
	}
	return string(out)
}

func object(t *testing.T, s string) map[string]any {
	t.Helper()
	var m map[string]any
	if err := json.Unmarshal([]byte(s), &m); err != nil {
		t.Fatalf("not an object: %v: %s", err, s)
	}
	return m
}

func fixture(t *testing.T, name string) string {
	t.Helper()
	b, err := os.ReadFile(filepath.Join("../testdata", name))
	if err != nil {
		t.Fatal(err)
	}
	return string(b)
}

var ops = map[string]float64{"on": 1, "off": 2, "toggle": 3, "bri": 4, "color": 5, "fx": 6, "pal": 7, "preset": 8, "flash": 9}

func TestCommandsRead(t *testing.T) {
	files, _ := filepath.Glob("../testdata/wire/command_*.json")
	if len(files) < 10 {
		t.Fatalf("only %d command fixtures", len(files))
	}
	for _, f := range files {
		t.Run(filepath.Base(f), func(t *testing.T) {
			in := fixture(t, "wire/"+filepath.Base(f))
			want, got := object(t, in), object(t, call(t, "parse", in))
			if got["kind"] != "command" || got["code"] != "" || got["id"] != want["id"] || got["op"] != ops[want["op"].(string)] {
				t.Fatalf("got %v", got)
			}
			for _, k := range []string{"ttl", "bri", "fx", "pal", "preset", "fade", "ms", "on", "color", "color2", "color3", "sx", "ix", "c1", "c2", "c3", "o1", "o2", "o3"} {
				w, ok := want[k]
				if !ok {
					w = float64(-1)
				}
				if s, isColor := w.(string); isColor {
					var c int
					fmt.Sscanf(s, "#%x", &c)
					w = float64(c)
				}
				if got[k] != w {
					t.Errorf("%s = %v, want %v", k, got[k], w)
				}
			}
		})
	}
}

func TestCommandsRefused(t *testing.T) {
	files, _ := filepath.Glob("../testdata/refused/*.json")
	if len(files) < 10 {
		t.Fatalf("only %d refused fixtures", len(files))
	}
	for _, f := range files {
		var x struct {
			Code    string
			Message json.RawMessage
		}
		if err := json.Unmarshal([]byte(fixture(t, "refused/"+filepath.Base(f))), &x); err != nil {
			t.Fatal(err)
		}
		if got := object(t, call(t, "parse", string(x.Message))); got["kind"] != "command" || got["code"] != x.Code {
			t.Errorf("%s: got %v, want %s", filepath.Base(f), got, x.Code)
		}
	}
}

func TestOtherMessages(t *testing.T) {
	good := `{"type":"command","id":"a1","op":"on","ttl":3000}`
	for _, c := range []struct{ name, in, kind string }{
		{"ping", fixture(t, "wire/ping.json"), "ping"},
		{"later type", `{"type":"dance","n":1,"b":true,"z":null}`, "unknown"},
		{"spaces", " { \"type\" : \"ping\" } \n", "ping"},
		{"empty", ``, "bad"},
		{"no type", `{}`, "bad"},
		{"list", `[1]`, "bad"},
		{"nested", `{"type":"ping","x":{}}`, "bad"},
		{"escape", "{\"type\":\"ping\",\"x\":\"a\\nb\"}", "bad"},
		{"fraction", `{"type":"ping","x":1.5}`, "bad"},
		{"huge number", `{"type":"ping","x":99999999999999999999}`, "bad"},
		{"two objects", `{"type":"ping"}{"type":"ping"}`, "bad"},
		{"trailing comma", `{"type":"ping",}`, "bad"},
		{"two types", `{"type":"ping","type":"command"}`, "bad"},
		{"command with no id", `{"type":"command","op":"on","ttl":3000}`, "bad"},
		{"id too long", `{"type":"command","id":"abcdefgh012345678","op":"on","ttl":3000}`, "bad"},
		{"id with other characters", `{"type":"command","id":"A-1","op":"on","ttl":3000}`, "bad"},
		{"too large", `{"type":"ping","x":"` + strings.Repeat("a", 2048) + `"}`, "bad"},
	} {
		if got := object(t, call(t, "parse", c.in)); got["kind"] != c.kind {
			t.Errorf("%s: got %v, want %s", c.name, got["kind"], c.kind)
		}
	}
	for n := range len(good) { // cut anywhere, it is refused and never read past
		if got := object(t, call(t, "parse", good[:n])); got["kind"] != "bad" {
			t.Errorf("cut at %d: got %v", n, got["kind"])
		}
	}
	neg := object(t, call(t, "parse", `{"type":"command","id":"a1","op":"on","ttl":3000,"fade":-1}`))
	if neg["code"] != "bad_value" {
		t.Errorf("a fade of -1 was taken for none: %v", neg)
	}
}

func TestWritten(t *testing.T) {
	for name, f := range map[string]string{"pong": "pong", "ok": "result_ok", "refused": "result_refused"} {
		if got, want := object(t, call(t, name, "")), object(t, fixture(t, "wire/"+f+".json")); !reflect.DeepEqual(got, want) {
			t.Errorf("%s = %v, want %v", name, got, want)
		}
	}
	call(t, "tight", "")
}

func TestLinkAnswers(t *testing.T) {
	for name, f := range map[string]string{"linkstart": "start", "linkdone": "linked"} {
		in := fixture(t, "link/"+f+".json")
		if got, want := object(t, call(t, name, in)), object(t, in); !reflect.DeepEqual(got, want) {
			t.Errorf("%s = %v, want %v", name, got, want)
		}
		if got := call(t, name, fixture(t, "link/waiting.json")); got != "null" {
			t.Errorf("%s took waiting.json: %s", name, got)
		}
	}
	bad := strings.Replace(fixture(t, "link/start.json"), "https://", "javascript:", 1)
	if got := call(t, "linkstart", bad); got != "null" {
		t.Errorf("took a url that is not http: %s", got)
	}
}

func TestStrings(t *testing.T) {
	for in, want := range map[string]string{
		`Café "late" 💡`: `Café "late" 💡`, "a\nb\x01c\x7f": "abc", `back\slash`: `back\slash`, "": "",
		"\xff\xc3": "��", "\xc0\xafx": "��x", "\xed\xa0\x80": "���",
		strings.Repeat("é", 80): strings.Repeat("é", 64), "cut \xf0\x9f": "cut ��",
	} {
		out := call(t, "string", in)
		var got string
		if err := json.Unmarshal([]byte(out), &got); err != nil || !utf8.ValidString(out) || got != want {
			t.Errorf("%q = %q (%v), want %q", in, got, err, want)
		}
	}
}
