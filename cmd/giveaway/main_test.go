package main

import (
	"strings"
	"testing"
)

func TestLook(t *testing.T) {
	clean := strings.Repeat("\xff", 100) + `cwled_{"ap":{"ssid":"WLED-AP"},"psk":"wled1234","hw":{"led":{"total":51}},"nw":{"ins":[{"ssid":"","psk":""}]}}`
	for name, c := range map[string]struct {
		dump string
		want int
	}{
		"reset":       {clean, 0},
		"typed":       {clean + "\x00hunter22\x00", 1},
		"wifi name":   {clean + `"ssid":"Home"`, 1},
		"wifi pass":   {clean + `"psk":"secret99"`, 1},
		"masked pass": {clean + `"psk":"********"`, 0},
		"link":        {clean + "cwled_1000_ABCDEFGH23_ABCDEFGHIJKLMNOPQRSTUVWX23", 1},
	} {
		got := look([]byte(c.dump), []string{"hunter22"})
		if len(got) != c.want {
			t.Errorf("%s: %v, want %d", name, got, c.want)
		}
		if strings.Contains(strings.Join(got, " "), "hunter22") {
			t.Errorf("%s: a secret was printed", name)
		}
	}
}
