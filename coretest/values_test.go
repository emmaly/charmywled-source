package coretest

import (
	"encoding/json"
	"strings"
	"testing"
)

// Each value of an effect has its own range, and one bad value refuses it all.
func TestEffectValues(t *testing.T) {
	for in, code := range map[string]string{
		`"fx":98,"ix":0`: "", `"fx":98,"ix":255`: "", `"fx":98,"ix":256`: "bad_value", `"fx":98,"ix":-1`: "bad_value",
		`"fx":98,"ix":"40"`: "bad_value", `"fx":98,"c3":31`: "", `"fx":98,"c3":32`: "bad_value",
		`"fx":98,"o1":1`: "", `"fx":98,"o3":2`: "bad_value", `"fx":98,"o1":true`: "bad_value",
		`"fx":98,"pal":256`: "bad_value", `"fx":98,"color3":"#00ff00"`: "", `"fx":98,"color2":"red"`: "bad_value", `"ix":40`: "bad_value",
	} {
		if got := object(t, call(t, "parse", `{"type":"command","id":"a","op":"fx","ttl":3000,`+in+`}`)); got["code"] != code {
			t.Errorf("fx with %s: %v, want %q", in, got["code"], code)
		}
	}
	for in, code := range map[string]string{`"color2":"#00ff00"`: "", `"color":"#00ff00","color3":"#000000"`: "", `"fade":0`: "bad_value", `"color":"#00ff00","color2":""`: "bad_value"} {
		if got := object(t, call(t, "parse", `{"type":"command","id":"a","op":"color","ttl":3000,`+in+`}`)); got["code"] != code {
			t.Errorf("color with %s: %v, want %q", in, got["code"], code)
		}
	}
	if got := object(t, call(t, "parse", `{"type":"command","id":"a","op":"flash","ttl":3000,"ms":500,"color2":"#00ff00"}`)); got["code"] != "bad_value" {
		t.Errorf("a flash with only a second color: %v", got)
	}
}

func TestReportTellsWhatEffectsTake(t *testing.T) {
	out := call(t, "report", "", "0", "3", "2", "128", "0", "7", "40")
	n := 0
	for _, line := range strings.Split(strings.TrimSpace(out), "\n") {
		var p struct {
			Has [][2]any `json:"fx_has"`
		}
		if err := json.Unmarshal([]byte(line), &p); err != nil || len(line) > 1024 {
			t.Fatalf("%d bytes, %v", len(line), err)
		}
		for _, e := range p.Has {
			if e[0] != float64(n) || len([]rune(e[1].(string))) <= 64 { // a name would be cut at 64
				t.Fatalf("entry %d is %v", n, e)
			}
			n++
		}
	}
	if n != 40 {
		t.Errorf("%d entries, want 40", n)
	}
}
