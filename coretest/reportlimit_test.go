package coretest

import (
	"encoding/json"
	"fmt"
	"strings"
	"testing"
)

// Lists that end anywhere in the 64th part, the last one there may be, still
// leave room for the end of the report.
func TestReportEndsWellAtTheLimit(t *testing.T) {
	inLast := 0
	for chars := 10; chars <= 40; chars++ {
		report := func(fx int) []string {
			return strings.Split(strings.TrimSpace(call(t, "report", "", "0", fmt.Sprint(fx), "300", fmt.Sprint(chars), "0", "10")), "\n") // a report number of 2 digits makes the lengths odd
		}
		most := 0 // the effects that fit when nothing else has to
		for _, p := range report(5000) {
			var part struct{ Fx []any }
			if err := json.Unmarshal([]byte(p), &part); err != nil {
				t.Fatalf("%v: %s", err, p)
			}
			most += len(part.Fx)
		}
		for fx := most - 16; fx <= most; fx++ {
			parts := report(fx)
			last := parts[len(parts)-1]
			if len(parts) != 64 || !json.Valid([]byte(last)) || len(last) > 1024 || !strings.HasSuffix(last, `"last":true}`) {
				t.Fatalf("%d effects of %d characters: %d parts, the last of %d bytes ends %q", fx, chars, len(parts), len(last), last[max(0, len(last)-30):])
			}
			if strings.Contains(last, `"fx"`) && strings.Contains(last, `"pal"`) {
				inLast++
			}
		}
	}
	if inLast < 100 {
		t.Errorf("only %d counts had both lists in the last part", inLast)
	}
}
