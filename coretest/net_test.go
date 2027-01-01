package coretest

import (
	"encoding/binary"
	"encoding/json"
	"fmt"
	"strconv"
	"strings"
	"testing"
)

type part struct {
	Type             string
	Rep, Part        int
	Last             bool
	Name             *string
	Leds, Max_bri    int
	Allow            []string
	Presets, Fx, Pal [][2]any
}

func report(t *testing.T, presets, fx, pal, chars, rows int) []part {
	t.Helper()
	var ps []part
	out := strings.TrimSpace(call(t, "report", "", strconv.Itoa(presets), strconv.Itoa(fx), strconv.Itoa(pal), strconv.Itoa(chars), strconv.Itoa(rows)))
	for i, line := range strings.Split(out, "\n") {
		if len(line) > 1024 {
			t.Fatalf("part %d is %d bytes", i+1, len(line))
		}
		var p part
		if err := json.Unmarshal([]byte(line), &p); err != nil {
			t.Fatalf("part %d: %v: %s", i+1, err, line)
		}
		if p.Type != "report" || p.Rep != 7 || p.Part != i+1 || (p.Name != nil) != (i == 0) {
			t.Fatalf("part %d: %+v", i+1, p)
		}
		ps = append(ps, p)
	}
	for i, p := range ps {
		if p.Last != (i == len(ps)-1) {
			t.Fatalf("part %d of %d: last = %v", i+1, len(ps), p.Last)
		}
	}
	return ps
}

func TestReportJoins(t *testing.T) {
	for chars := 4; chars <= 64; chars++ { // each length ends a part at another byte
		var lists [3][][2]any
		ps := report(t, 30, 90, 40, chars, 63)
		for _, p := range ps {
			lists[0], lists[1], lists[2] = append(lists[0], p.Presets...), append(lists[1], p.Fx...), append(lists[2], p.Pal...)
		}
		for l, want := range []int{30, 90, 40} {
			if len(lists[l]) != want {
				t.Fatalf("names of %d: list %d has %d entries, want %d", chars, l, len(lists[l]), want)
			}
			for i, e := range lists[l] {
				id := i
				if l == 0 {
					id++
				}
				s := e[1].(string)
				if e[0] != float64(id) || !strings.HasPrefix(s, fmt.Sprintf("%d\"", id)) || len([]rune(s)) != max(chars, len(strconv.Itoa(id))+1) {
					t.Fatalf("names of %d: list %d entry %d is %v", chars, l, i, e)
				}
			}
		}
	}
}

func TestReportRows(t *testing.T) {
	p := report(t, 3, 0, 0, 4, 0)
	if len(p) != 1 || p[0].Allow != nil || p[0].Presets != nil || *p[0].Name != "Desk" || p[0].Leds != 102 || p[0].Max_bri != 80 {
		t.Errorf("all off: %+v", p)
	}
	if p := report(t, 3, 0, 0, 4, 1|1<<3); fmt.Sprint(p[0].Allow) != "[power presets]" || len(p[0].Presets) != 3 {
		t.Errorf("power and presets: %+v", p)
	}
}

// A light with every preset named in 32 emoji, and names for its effects and
// palettes as long as they come, is told in full.
func TestReportFull(t *testing.T) {
	n := len(report(t, 250, 0, 0, 32, 63)) + len(report(t, 0, 256, 256, 8, 63))
	if n > 64 {
		t.Errorf("%d parts, and the hub takes 64", n)
	}
}

// More than the hub takes is cut, not sent and dropped whole.
func TestReportTooMuch(t *testing.T) {
	ps := report(t, 250, 256, 256, 64, 63)
	if len(ps) != 64 || len(ps[0].Presets) == 0 {
		t.Errorf("%d parts, want 64", len(ps))
	}
}

func TestMask(t *testing.T) {
	for _, n := range []int{0, 1, 125, 126, 1024} {
		in := strings.Repeat("abcdefg", 200)[:n]
		f := []byte(call(t, "mask", in))
		at, size := 2, int(f[1]&0x7f)
		if size == 126 {
			at, size = 4, int(binary.BigEndian.Uint16(f[2:]))
		}
		if f[0] != 0x81 || f[1]&0x80 == 0 || size != n || len(f) != at+4+n {
			t.Fatalf("%d bytes: bad head % x", n, f[:at])
		}
		body := f[at+4:]
		for i := range body {
			body[i] ^= f[at+i%4]
		}
		if string(body) != in {
			t.Errorf("%d bytes: body differs", n)
		}
	}
}

func TestFrameHead(t *testing.T) {
	for in, want := range map[string]string{
		"\x81\x05": "0 1 5", "\x81\x7e\x01\x00": "0 1 256", "\x89\x00": "0 9 0", "\x88\x02": "0 8 2",
		"": "1 0 0", "\x81": "1 0 0", "\x81\x7e\x01": "1 0 0",
		"\x82\x05": "2 0 0", "\x01\x05": "2 0 0", "\x80\x05": "2 0 0", "\xc1\x05": "2 0 0", "\x81\x85": "2 0 0",
		"\x81\x7f": "2 0 0", "\x81\x7e\x08\x01": "2 0 0", "\x89\x7e\x00\x7e": "2 0 0", "\x83\x00": "2 0 0",
	} {
		if got := call(t, "head", in); got != want {
			t.Errorf("% x: got %s, want %s", in, got, want)
		}
	}
}

func TestRetry(t *testing.T) {
	for _, rnd := range []string{"0", "4294967295", "123456789"} {
		var w []int
		for _, f := range strings.Fields(call(t, "retry", "", rnd)) {
			n, _ := strconv.Atoi(f)
			w = append(w, n)
		}
		for i, mid := range []int{2000, 4000, 8000, 16000, 32000, 64000, 128000, 256000, 300000, 300000, 2000} {
			if w[i] < mid*3/4 || w[i] > mid*5/4 {
				t.Errorf("wait %d is %d, want about %d", i, w[i], mid)
			}
		}
		if w[11] != 0 || w[12] < 300000 {
			t.Errorf("401 waits %d, already connected waits %d", w[11], w[12])
		}
	}
}

func TestSameOrigin(t *testing.T) {
	for _, c := range []struct {
		host, origin string
		want         string
	}{
		{"10.10.10.150", "http://10.10.10.150", "1"},
		{"10.10.10.150:8080", "http://10.10.10.150:8080", "1"},
		{"wled-364398.local", "http://wled-364398.local", "1"},
		{"10.10.10.150", "", "0"},
		{"10.10.10.150", "null", "0"},
		{"10.10.10.150", "https://10.10.10.150", "0"},
		{"10.10.10.150", "http://evil.example", "0"},
		{"10.10.10.150", "http://10.10.10.150.evil.example", "0"},
		{"evil.example", "http://evil.example", "0"}, // a name that was pointed here
		{"10.10.10.evil", "http://10.10.10.evil", "0"},
		{"a.b.local", "http://a.b.local", "0"},
		{".local", "http://.local", "0"},
		{"10.10.10", "http://10.10.10", "0"},
		{"10.10.10.1:x", "http://10.10.10.1:x", "0"},
		{"", "http://", "0"},
	} {
		if got := call(t, "origin", "", c.host, c.origin); got != c.want {
			t.Errorf("host %q, origin %q: got %s, want %s", c.host, c.origin, got, c.want)
		}
	}
}
