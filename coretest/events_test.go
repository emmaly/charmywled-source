package coretest

import (
	"strings"
	"testing"
)

func TestWatch(t *testing.T) {
	// time, brightness, color, effect, segment, preset, quiet, origin (-1: nobody said), command
	const start = "10,128,255,0,0,0,0,-1"
	for name, c := range map[string]struct{ steps, want []string }{
		"starting is not an event": {[]string{start, "3000,128,255,0,0,0,0,-1"}, nil},
		"a dragged slider is one event": {[]string{start, "2000,140,255,0,0,0,0,-1", "2200,160,255,0,0,0,0,-1", "2600,204,255,0,0,0,0,-1"},
			[]string{`3100 {"type":"event","kind":"bri_changed","seq":1,"origin":"local","bri":80,"prev_bri":50}`}},
		"off, then on": {[]string{start, "2000,0,255,0,0,0,0,-1", "3000,255,255,0,0,0,0,-1"},
			[]string{`2500 {"type":"event","kind":"turned_off","seq":1,"origin":"local","bri":50}`, `3500 {"type":"event","kind":"turned_on","seq":2,"origin":"local","bri":100}`}},
		"off and on again at once is nothing": {[]string{start, "2000,0,255,0,0,0,0,-1", "2300,128,255,0,0,0,0,-1"}, nil},
		"a command's change has its ID": {[]string{start, "2000,128,16711680,0,0,0,0,1,k3v9x2"},
			[]string{`2500 {"type":"event","kind":"color_changed","seq":1,"origin":"command","cmd":"k3v9x2","color":"#ff0000","prev_color":"#0000ff"}`}},
		"a change just after a command's is the command's too": {[]string{start, "2000,128,16711680,0,0,0,0,1,abc", "2200,128,16711680,9,0,0,0,0"},
			[]string{`2700 {"type":"event","kind":"color_changed","seq":1,"origin":"command","cmd":"abc","color":"#ff0000","prev_color":"#0000ff"}`,
				`2700 {"type":"event","kind":"fx_changed","seq":2,"origin":"command","cmd":"abc","fx":9,"prev_fx":0}`}},
		"a command that changed nothing is forgotten": {[]string{start, "2000,128,255,0,0,0,0,1,abc", "3000,128,255,9,0,0,0,-1"},
			[]string{`3500 {"type":"event","kind":"fx_changed","seq":1,"origin":"local","fx":9,"prev_fx":0}`}},
		"another light's change": {[]string{start, "2000,0,255,0,0,0,0,2"}, []string{`2500 {"type":"event","kind":"turned_off","seq":1,"origin":"sync","bri":50}`}},
		"a preset":               {[]string{start, "2000,128,255,0,0,4,0,-1", "3000,128,255,0,0,0,0,-1"}, []string{`2500 {"type":"event","kind":"preset_applied","seq":1,"origin":"local","preset":4}`}},
		"another segment is not a change": {[]string{start, "2000,128,1,9,1,0,0,-1", "3000,128,2,9,1,0,0,-1"},
			[]string{`3500 {"type":"event","kind":"color_changed","seq":1,"origin":"local","color":"#000002","prev_color":"#000001"}`}},
		"a nightlight is quiet, and so is how it ends": {[]string{start, "2000,128,255,3,0,0,2,-1", "4000,128,255,4,0,0,2,-1", "4100,0,255,4,0,0,0,-1", "6000,128,255,4,0,0,0,-1"},
			[]string{`6500 {"type":"event","kind":"turned_on","seq":1,"origin":"local","bri":50}`}},
		"turning off and on during a playlist is told": {[]string{start, "2000,128,255,3,0,4,1,-1", "4000,0,255,3,0,0,1,-1", "6000,128,9,3,0,0,1,-1", "8000,128,7,5,0,6,1,-1"},
			[]string{`4500 {"type":"event","kind":"turned_off","seq":1,"origin":"local","bri":50}`, `6500 {"type":"event","kind":"turned_on","seq":2,"origin":"local","bri":50}`}},
		"what a nightlight puts back as it ends is quiet": {[]string{start, "2000,128,9,104,0,0,2,-1", "5000,128,9,104,0,0,0,-1", "5100,128,255,0,0,0,0,-1"}, nil},
		"too small to tell in percent":                    {[]string{start, "2000,127,255,0,0,0,0,-1"}, nil},
	} {
		got := strings.TrimSpace(call(t, "watch", "", c.steps...))
		if want := strings.Join(c.want, "\n"); got != want {
			t.Errorf("%s:\n got %s\nwant %s", name, got, want)
		}
	}
}

func TestPresses(t *testing.T) {
	for in, want := range map[string]string{
		"100 200":                 "560:1",        // a short one, known 350 ms after it ends
		"100 200 400 500":         "500:2",        // a double one, at once
		"100 200 700 800":         "560:1 1160:1", // two short ones
		"100 900":                 "710:3",        // a long one, while still held
		"100 200 400 1200":        "1010:3",       // short, then held: only the long one
		"100 130":                 "",             // a bounce
		"100 200 400 500 600 700": "500:2 1060:1",
	} {
		if got := strings.TrimSpace(call(t, "presses", "", strings.Fields(in)...)); got != want {
			t.Errorf("%s: got %q, want %q", in, got, want)
		}
	}
	if got, want := object(t, call(t, "button", "")), object(t, fixture(t, "wire/event_button.json")); got["press"] != want["press"] || len(got) != len(want) {
		t.Errorf("got %v, want %v", got, want)
	}
}
