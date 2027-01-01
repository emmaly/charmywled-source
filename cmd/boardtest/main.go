// Command boardtest sends every kind of command to a real light and checks
// what WLED did. It ends the light's link, so save that first:
//
//	esptool --port <port> read-flash 0x9000 0x5000 nvs.bin
//
// and write it back after. It needs firmware that trusts its authority:
//
//	go run ./cmd/boardtest -dir ~/boardtest -keys
//	go run ./cmd/build -dev ~/boardtest/ca.pem     and put that on the light
//	go run ./cmd/boardtest -dir ~/boardtest -light 192.168.1.50 -addr 192.168.1.20:8081
//
// The light needs a named preset, and is left as it was. It never runs an
// effect that strobes.
package main

import (
	"bytes"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"log"
	"math"
	"net/http"
	"net/url"
	"os"
	"strings"
	"time"
)

// The permission rows.
const power, color, presets = 1, 2, 8

type tester struct {
	light  string
	s      *standIn
	n      int
	failed int
}

type state struct {
	On  bool
	Bri int
	Ps  int
	Seg []struct {
		Fx, Sx, Ix, Pal, C1, C2, C3 int
		O1                          bool
		Col                         [][]int
	}
}

func main() {
	log.SetFlags(0)
	dir := flag.String("dir", "", "folder for the test authority")
	keys := flag.Bool("keys", false, "only make the authority")
	light := flag.String("light", "", "the light's address")
	addr := flag.String("addr", "", "this machine's address and port")
	flag.Parse()
	if *dir == "" || !*keys && (*light == "" || *addr == "") {
		flag.Usage()
		os.Exit(2)
	}
	if *keys {
		if _, _, err := authority(*dir); err != nil {
			log.Fatal(err)
		}
		return
	}
	t := &tester{light: *light, s: &standIn{results: make(chan map[string]any, 64), events: make(chan map[string]any, 256), up: make(chan struct{}, 1)}}
	if err := t.s.listen(*dir, *addr); err != nil {
		log.Fatal(err)
	}
	var before json.RawMessage
	t.get("/json/state", &before)
	t.run(*addr)
	t.wled(string(before))
	if t.failed > 0 {
		log.Fatalf("%d checks failed", t.failed)
	}
	log.Print("all checks passed")
}

func (t *tester) get(path string, v any) {
	r, err := http.Get("http://" + t.light + path)
	if err != nil {
		log.Fatal(err)
	}
	defer r.Body.Close()
	if err := json.NewDecoder(r.Body).Decode(v); err != nil {
		log.Fatalf("%s: %v", path, err)
	}
}

func (t *tester) wled(body string) {
	r, err := http.Post("http://"+t.light+"/json/state", "application/json", strings.NewReader(body))
	if err != nil {
		log.Fatal(err)
	}
	r.Body.Close()
	time.Sleep(150 * time.Millisecond)
}

func (t *tester) page(form url.Values) map[string]any {
	req, err := http.NewRequest("POST", "http://"+t.light+"/charmy/api", strings.NewReader(form.Encode()))
	if err != nil {
		log.Fatal(err)
	}
	req.Header.Set("Origin", "http://"+t.light)
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	r, err := http.DefaultClient.Do(req)
	if err != nil {
		log.Fatal(err)
	}
	defer r.Body.Close()
	b, err := io.ReadAll(r.Body)
	if err != nil {
		log.Fatal(err)
	}
	var m map[string]any
	if !bytes.HasPrefix(b, []byte("[")) {
		if err := json.Unmarshal(b, &m); err != nil {
			log.Fatalf("%v: %s", err, b)
		}
	}
	return m
}

func (t *tester) allow(rows, most int) {
	t.page(url.Values{"do": {"allow"}, "rows": {fmt.Sprint(rows)}, "max": {fmt.Sprint(most)}, "name": {""}})
}

func (t *tester) check(ok bool, format string, args ...any) {
	if !ok {
		t.failed++
		log.Printf("FAIL "+format, args...)
	}
}

// ask sends one command and returns "" or the code it was refused with.
func (t *tester) ask(fields string) string {
	t.n++
	id := fmt.Sprintf("t%d", t.n)
	start := time.Now()
	if err := t.s.send(fmt.Sprintf(`{"type":"command","id":%q,"ttl":3000,%s}`, id, fields)); err != nil {
		log.Fatal(err)
	}
	select {
	case r := <-t.s.results:
		t.check(r["id"] == id, "%s: the answer is for %v", fields, r["id"])
		if took := time.Since(start); took > 700*time.Millisecond {
			log.Printf("slow: %s took %s", fields, took.Round(time.Millisecond))
		}
		code, _ := r["code"].(string)
		return code
	case <-time.After(5 * time.Second):
		log.Fatalf("no answer to %s", fields)
		return ""
	}
}

// do sends a command that should work, then looks at the light.
func (t *tester) do(fields, what string, want func(state) bool) {
	time.Sleep(210 * time.Millisecond) // the light takes 5 a second
	code := t.ask(fields)
	t.check(code == "", "%s: refused as %s", fields, code)
	var s state
	t.get("/json/state", &s)
	if len(s.Seg) == 0 {
		log.Fatal("the light has no segment")
	}
	ok := want(s)
	t.check(ok, "%s: %+v", what, s)
	if ok && code == "" {
		log.Print("ok   ", what)
	}
}

func (t *tester) refused(fields, code string) {
	time.Sleep(210 * time.Millisecond)
	got := t.ask(fields)
	t.check(got == code, "%s: answered %q, want %q", fields, got, code)
	if got == code {
		log.Printf("ok   %s is refused: %s", fields, code)
	}
}

func rgb(c []int, r, g, b int) bool { return len(c) >= 3 && c[0] == r && c[1] == g && c[2] == b }

func (t *tester) link(addr string) {
	t.page(url.Values{"do": {"server"}, "server": {addr}})
	t.page(url.Values{"do": {"connect"}})
	for range 40 {
		time.Sleep(500 * time.Millisecond)
		m := t.page(url.Values{"do": {"status"}})
		if m["phase"] == "confirm" {
			t.page(url.Values{"do": {"keep"}})
		}
		if m["phase"] == "connected" {
			return
		}
	}
	log.Fatalf("the light did not connect: %v", t.page(url.Values{"do": {"status"}}))
}

func (t *tester) report() map[string][]any {
	select {
	case <-t.s.up:
	case <-time.After(10 * time.Second):
		log.Fatal("no report")
	}
	t.s.mu.Lock()
	defer t.s.mu.Unlock()
	all := map[string][]any{}
	for _, p := range t.s.reports {
		for _, k := range []string{"presets", "fx", "pal", "fx_has"} {
			l, _ := p[k].([]any)
			all[k] = append(all[k], l...)
		}
	}
	return all
}

func (t *tester) run(addr string) {
	t.wled(`{"on":true,"bri":60,"transition":0,"seg":{"id":0,"sel":true,"fx":0,"col":[[10,20,30],[1,2,3],[4,5,6]]}}`)
	t.link(addr)
	log.Printf("hello: %v", t.s.hello)

	for _, f := range []string{`"op":"on"`, `"op":"color","color":"#ff0000"`, `"op":"fx","fx":98`, `"op":"preset","preset":1`, `"op":"flash","color":"#ff0000","ms":500`} {
		t.refused(f, "not_allowed")
	}
	select { // the reports so far
	case <-t.s.up:
	default:
	}
	t.allow(power|color|presets, 50)
	rep := t.report()
	log.Printf("report: %d presets, %d effects, %d palettes, %d with values", len(rep["presets"]), len(rep["fx"]), len(rep["pal"]), len(rep["fx_has"]))
	has := ""
	for _, e := range rep["fx_has"] {
		if p := e.([]any); p[0] == 98.0 {
			has = p[1].(string)
		}
	}
	t.check(has == "!,% of fill,,,,One color;!,!;!", "Percent takes %q", has)

	first := t.calmPreset(rep["presets"])

	t.do(`"op":"bri","bri":20`, "brightness 20%", func(s state) bool { return s.On && s.Bri == 51 })
	t.do(`"op":"bri","bri":100`, "brightness is held to the 50% limit", func(s state) bool { return s.Bri == 128 })
	t.do(`"op":"off"`, "off", func(s state) bool { return !s.On })
	t.do(`"op":"toggle"`, "toggle on", func(s state) bool { return s.On && s.Bri == 128 })
	t.do(`"op":"toggle"`, "toggle off", func(s state) bool { return !s.On })
	t.wled(`{"on":true,"bri":255}`)
	t.wled(`{"on":false}`)
	t.do(`"op":"on"`, "on is held to the limit", func(s state) bool { return s.On && s.Bri == 128 })
	t.do(`"op":"bri","bri":16`, "brightness 16%", func(s state) bool { return s.Bri == 41 })
	t.do(`"op":"color","color":"#8000ff"`, "color", func(s state) bool { return rgb(s.Seg[0].Col[0], 128, 0, 255) && rgb(s.Seg[0].Col[1], 1, 2, 3) })
	t.do(`"op":"color","color2":"#000040"`, "second color only", func(s state) bool {
		return rgb(s.Seg[0].Col[0], 128, 0, 255) && rgb(s.Seg[0].Col[1], 0, 0, 64) && rgb(s.Seg[0].Col[2], 4, 5, 6)
	})
	t.do(`"op":"fx","fx":98,"ix":40`, "Percent at 40, with its other defaults", func(s state) bool {
		g := s.Seg[0]
		return g.Fx == 98 && g.Ix == 40 && g.Sx == 128 && !g.O1
	})
	for _, v := range []int{0, 25, 73, 100, 160, 55} {
		t.do(fmt.Sprintf(`"op":"fx","fx":98,"ix":%d`, v), fmt.Sprintf("Percent moves to %d", v), func(s state) bool { return s.Seg[0].Fx == 98 && s.Seg[0].Ix == v && s.Seg[0].Sx == 128 })
	}
	t.do(`"op":"fx","fx":98,"ix":60,"sx":200,"o1":1,"pal":11,"color":"#00ff00","color2":"#100000"`, "Percent with every value it takes", func(s state) bool {
		g := s.Seg[0]
		return g.Ix == 60 && g.Sx == 200 && g.O1 && g.Pal == 11 && rgb(g.Col[0], 0, 255, 0) && rgb(g.Col[1], 16, 0, 0)
	})
	t.do(`"op":"pal","pal":0`, "palette", func(s state) bool { return s.Seg[0].Pal == 0 })
	t.refused(`"op":"fx","fx":23`, "not_allowed")
	t.refused(`"op":"fx","fx":250`, "not_found")
	t.refused(`"op":"pal","pal":199`, "not_found")
	t.refused(`"op":"preset","preset":249`, "not_found")
	t.refused(`"op":"dance"`, "unsupported")
	t.refused(`"op":"fx","fx":98,"ix":300`, "bad_value")

	// A flash, and what puts it back or does not.
	t.wled(`{"on":true,"bri":41,"seg":{"fx":98,"ix":60,"col":[[0,0,200]]}}`)
	red := func(s state) bool { return s.On && s.Bri == 41 && s.Seg[0].Fx == 0 && rgb(s.Seg[0].Col[0], 255, 0, 0) }
	was := func(s state) bool {
		return s.Bri == 41 && s.Seg[0].Fx == 98 && s.Seg[0].Ix == 60 && rgb(s.Seg[0].Col[0], 0, 0, 200)
	}
	look := func(what string, want func(state) bool) {
		var s state
		t.get("/json/state", &s)
		t.check(want(s), "%s: %+v", what, s)
		if want(s) {
			log.Print("ok   ", what)
		}
	}
	t.do(`"op":"flash","color":"#ff0000","ms":1000`, "flash", red)
	time.Sleep(1200 * time.Millisecond)
	look("the flash puts back what it covered", was)
	t.do(`"op":"flash","color":"#ff0000","ms":1000`, "flash again", red)
	t.do(`"op":"flash","color":"#00ff00","ms":2000`, "a second flash takes over", func(s state) bool { return rgb(s.Seg[0].Col[0], 0, 255, 0) })
	time.Sleep(1100 * time.Millisecond)
	look("and is longer", func(s state) bool { return rgb(s.Seg[0].Col[0], 0, 255, 0) })
	time.Sleep(1200 * time.Millisecond)
	look("then the first state is back", was)
	t.do(`"op":"flash","color":"#ff0000","ms":1500`, "flash", red)
	t.do(`"op":"bri","bri":20`, "a command during a flash puts back first", func(s state) bool { return s.Bri == 51 && s.Seg[0].Fx == 98 && rgb(s.Seg[0].Col[0], 0, 0, 200) })
	t.do(`"op":"flash","color":"#ff0000","ms":1000`, "flash", func(s state) bool { return rgb(s.Seg[0].Col[0], 255, 0, 0) })
	t.wled(`{"seg":{"col":[[9,8,7]]}}`)
	time.Sleep(1300 * time.Millisecond)
	look("a person's change during a flash stays", func(s state) bool { return rgb(s.Seg[0].Col[0], 9, 8, 7) })
	for range 5 {
		t.wled(`{"on":false}`)
		start := time.Now()
		t.do(`"op":"flash","color":"#ff0000","ms":1500`, "flash while off", func(s state) bool { return s.On && rgb(s.Seg[0].Col[0], 255, 0, 0) })
		if took := time.Since(start); took > 700*time.Millisecond {
			log.Printf("slow: a command and a look took %s", took.Round(time.Millisecond))
		}
		time.Sleep(1700 * time.Millisecond)
		look("and it is off again", func(s state) bool { return !s.On && rgb(s.Seg[0].Col[0], 9, 8, 7) })
	}

	t.allow(color|presets, 50)
	t.refused(`"op":"flash","color":"#ff0000","ms":500`, "not_allowed") // it is off
	t.do(`"op":"color","color":"#090807"`, "color alone leaves it off", func(s state) bool { return !s.On })
	t.allow(power|color|presets, 50)

	// A nightlight and a flash do not mix.
	t.wled(`{"on":true,"bri":41,"seg":{"fx":98,"ix":60,"col":[[0,0,200]]}}`)
	t.do(`"op":"flash","color":"#ff0000","ms":3000`, "flash", red)
	t.wled(`{"nl":{"on":true,"dur":1,"mode":1,"tbri":0}}`)
	time.Sleep(300 * time.Millisecond)
	look("a nightlight that starts puts the flash back", func(s state) bool { return s.Seg[0].Fx == 98 && rgb(s.Seg[0].Col[0], 0, 0, 200) })
	t.refused(`"op":"flash","color":"#ff0000","ms":500`, "failed")
	t.wled(`{"on":true,"bri":41,"nl":{"on":false}}`)

	// A change without a fade does not take one that is still running. The power
	// that WLED estimates shows how bright the light really is.
	milliamps := func() int {
		var info struct{ Leds struct{ Pwr int } }
		t.get("/json/info", &info)
		return info.Leds.Pwr
	}
	t.wled(`{"on":true,"bri":10,"seg":{"fx":0,"col":[[255,255,255]]}}`)
	t.do(`"op":"bri","bri":12,"fade":20000`, "a long fade", func(s state) bool { return s.Bri == 31 })
	t.do(`"op":"bri","bri":50`, "then a change without one", func(s state) bool { return s.Bri == 128 })
	time.Sleep(700 * time.Millisecond)
	soon := milliamps()
	time.Sleep(3 * time.Second)
	later := milliamps()
	t.check(soon > 0 && soon >= later-5, "the light was still fading: %d mA, then %d", soon, later)
	log.Printf("     %d mA at once, then %d", soon, later)

	// One that changes nothing leaves a running fade alone.
	t.wled(`{"on":true,"bri":10}`)
	t.do(`"op":"bri","bri":50,"fade":6000`, "a fade", func(s state) bool { return s.Bri == 128 })
	t.do(`"op":"on"`, "then a command that changes nothing", func(s state) bool { return s.On })
	time.Sleep(time.Second)
	soon = milliamps()
	time.Sleep(7 * time.Second)
	later = milliamps()
	t.check(soon < later-100, "the fade was cut short: %d mA, then %d", soon, later)
	log.Printf("     %d mA on the way, then %d", soon, later)

	t.do(fmt.Sprintf(`"op":"preset","preset":%d`, first), "preset", func(s state) bool { return s.Ps == first })
	t.wled(`{"seg":{"fx":0}}`)
	t.do(fmt.Sprintf(`"op":"preset","preset":%d,"fade":1000`, first), "preset with a fade", func(s state) bool { return s.Ps == first })
	t.wled(`{"on":true,"bri":10}`)
	t.do(`"op":"bri","bri":40,"fade":2000`, "brightness with a fade", func(s state) bool { return s.Bri == 102 })

	// A preset and a color sent together happen in that order.
	time.Sleep(3 * time.Second)
	for _, f := range []string{fmt.Sprintf(`"id":"o1","op":"preset","preset":%d`, first), `"id":"o2","op":"color","color":"#010203"`} {
		if err := t.s.send(`{"type":"command","ttl":3000,` + f + `}`); err != nil {
			log.Fatal(err)
		}
	}
	<-t.s.results
	<-t.s.results
	time.Sleep(300 * time.Millisecond)
	look("a color after a preset stays on top", func(s state) bool { return rgb(s.Seg[0].Col[0], 1, 2, 3) })

	// A run of commands is spread out, so it cannot strobe.
	time.Sleep(3 * time.Second)
	start := time.Now()
	for i := range 9 {
		if err := t.s.send(fmt.Sprintf(`{"type":"command","id":"p%d","ttl":3000,"op":"color","color":"#010203"}`, i)); err != nil {
			log.Fatal(err)
		}
	}
	for range 9 {
		r := <-t.s.results
		t.check(r["ok"] == true, "one of nine at once: %v", r)
	}
	took := time.Since(start)
	t.check(took > 1300*time.Millisecond && took < 2500*time.Millisecond, "nine at once took %s", took)
	log.Printf("nine at once took %s", took.Round(time.Millisecond))

	t.withOn(first)
	t.told(first)

	// Forty at once: each gets one answer, and most are refused as busy.
	time.Sleep(5 * time.Second)
	codes := map[string]int{}
	for i := range 40 {
		if err := t.s.send(fmt.Sprintf(`{"type":"command","id":"b%d","ttl":3000,"op":"bri","bri":16}`, i)); err != nil {
			log.Fatal(err)
		}
	}
	end := time.After(6 * time.Second)
	for got := 0; got < 40; got++ {
		select {
		case r := <-t.s.results:
			c, _ := r["code"].(string)
			codes[c]++
		case <-end:
			got = 40
		}
	}
	total := 0
	for _, n := range codes {
		total += n
	}
	t.check(total == 40 && codes[""] >= 10 && codes["busy"] >= 10, "forty at once: %v", codes)
	log.Printf("forty at once: %d done, %d busy", codes[""], codes["busy"])
	time.Sleep(4 * time.Second)

	// How long a command takes from here to the light and back.
	var sum, worst time.Duration
	for range 40 {
		time.Sleep(250 * time.Millisecond)
		start := time.Now()
		t.check(t.ask(`"op":"fx","fx":98,"ix":50`) == "", "a steady command was refused")
		d := time.Since(start)
		sum += d
		worst = time.Duration(math.Max(float64(worst), float64(d)))
	}
	log.Printf("command to answer: %s on average, %s at worst", (sum / 40).Round(time.Millisecond), worst.Round(time.Millisecond))
	var info struct {
		Freeheap, Uptime int
		Leds             struct{ Fps int }
	}
	t.get("/json/info", &info)
	log.Printf("free memory %d, %d frames a second, up %d s", info.Freeheap, info.Leds.Fps, info.Uptime)
}

// calmPreset picks a named preset that cannot strobe.
func (t *tester) calmPreset(named []any) int {
	var all map[string]struct {
		Win, Playlist json.RawMessage
		Seg           json.RawMessage
	}
	t.get("/presets.json", &all)
	strobes := map[int]bool{1: true, 5: true, 7: true, 22: true, 23: true, 24: true, 25: true, 26: true, 31: true, 32: true, 45: true, 57: true, 68: true, 78: true, 116: true}
	for _, e := range named {
		id := int(e.([]any)[0].(float64))
		p := all[fmt.Sprint(id)]
		var segs []struct{ Fx int }
		if json.Unmarshal(p.Seg, &segs) != nil || p.Win != nil || p.Playlist != nil {
			continue
		}
		calm := len(segs) > 0
		for _, s := range segs {
			calm = calm && !strobes[s.Fx]
		}
		if calm {
			return id
		}
	}
	log.Fatal("the light needs a named preset that does not strobe")
	return 0
}
