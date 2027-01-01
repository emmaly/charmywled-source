package main

import (
	"fmt"
	"log"
	"strings"
	"time"
)

// withOn checks the field that turns on a light that is off with its change.
func (t *tester) withOn(preset int) {
	off := func() {
		t.wled(`{"on":true,"bri":41,"transition":0,"seg":{"fx":0,"col":[[1,1,1]]}}`)
		t.wled(`{"on":false}`)
	}
	off()
	t.do(`"op":"color","color":"#000030","on":1`, "color, and on", func(s state) bool { return s.On && s.Bri == 41 && rgb(s.Seg[0].Col[0], 0, 0, 48) })
	off()
	t.do(`"op":"fx","fx":98,"ix":30,"on":1,"fade":500`, "effect, and on", func(s state) bool { return s.On && s.Seg[0].Fx == 98 && s.Seg[0].Ix == 30 })
	off()
	t.do(fmt.Sprintf(`"op":"preset","preset":%d,"on":1`, preset), "preset, and on", func(s state) bool { return s.On && s.Ps == preset })
	off()
	t.allow(color|presets, 50)
	t.refused(`"op":"color","color":"#000030","on":1`, "not_allowed")
	t.wled(`{"on":true}`)
	t.do(`"op":"color","color":"#000031","on":1`, "on needs no permission when it is on", func(s state) bool { return rgb(s.Seg[0].Col[0], 0, 0, 49) })
	t.refused(`"op":"color","color":"#000030","on":0`, "bad_value")
	t.allow(power|color|presets, 50)
}

// hear returns the events of the next while, as short text.
func (t *tester) hear() string {
	time.Sleep(1200 * time.Millisecond)
	var all []string
	for {
		select {
		case e := <-t.s.events:
			s := fmt.Sprintf("%v %v", e["origin"], e["kind"])
			for _, k := range []string{"bri", "prev_bri", "color", "prev_color", "fx", "prev_fx", "preset"} {
				if v, ok := e[k]; ok {
					s += fmt.Sprintf(" %v", v)
				}
			}
			all = append(all, s)
		default:
			return strings.Join(all, "; ")
		}
	}
}

func (t *tester) told(preset int) {
	const tell = 16
	expect := func(what, want string) {
		got := t.hear()
		t.check(got == want, "%s: told %q, want %q", what, got, want)
		if got == want {
			log.Printf("ok   %s: %s", what, got)
		}
	}
	t.wled(`{"on":true,"bri":51,"transition":0,"seg":{"fx":98,"ix":30,"col":[[0,0,48]]}}`)
	t.hear()
	t.wled(`{"bri":102}`)
	expect("nothing is told without its row", "")
	t.allow(power|color|presets|tell, 100)
	expect("allowing it is not an event", "")
	for _, b := range []int{110, 130, 150, 204} {
		t.wled(fmt.Sprintf(`{"bri":%d}`, b))
	}
	expect("a dragged slider", "local bri_changed 80 40")
	t.wled(`{"seg":{"fx":0,"col":[[0,48,0]]}}`)
	expect("a color and an effect", "local color_changed #003000 #000030; local fx_changed 0 98")
	t.wled(`{"on":false}`)
	expect("off", "local turned_off 80")
	t.wled(`{"on":true}`)
	expect("on", "local turned_on 80")
	t.ask(`"op":"bri","bri":20`)
	expect("a command", "command bri_changed 20 80")
	t.ask(`"op":"bri","bri":40,"fade":2000`)
	expect("a command with a fade", "command bri_changed 40 20")
	t.ask(`"op":"flash","color":"#300000","ms":800`)
	expect("a flash", "")
	t.ask(`"op":"flash","color":"#300000","ms":900`)
	t.ask(`"op":"color","color":"#000010"`)
	expect("a color during a flash", "command color_changed #000010 #003000")
	t.ask(`"op":"flash","color":"#300000","ms":3000`)
	time.Sleep(700 * time.Millisecond)
	t.wled(`{"bri":77}`)
	expect("the brightness set by hand during a flash", "local bri_changed 30 40")
	var s state
	t.get("/json/state", &s)
	t.check(s.Bri == 77 && s.Seg[0].Fx == 0 && rgb(s.Seg[0].Col[0], 0, 0, 16), "after it: %+v", s)
	t.ask(`"op":"fx","fx":98,"ix":30`)
	t.ask(`"op":"flash","color":"#300000","ms":3000`)
	time.Sleep(700 * time.Millisecond)
	t.hear()
	t.wled(`{"seg":{"col":[[0,0,33]]}}`)
	expect("a color set by hand during a flash", "local color_changed #000021 #000010")
	t.get("/json/state", &s)
	t.check(s.Seg[0].Fx == 98 && rgb(s.Seg[0].Col[0], 0, 0, 33), "after it: %+v", s)
	t.wled(fmt.Sprintf(`{"playlist":{"ps":[%d,%[1]d],"dur":[600,600],"transition":0}}`, preset))
	t.hear()
	t.wled(`{"on":false}`)
	got := t.hear()
	t.check(strings.HasPrefix(got, "local turned_off"), "off during a playlist: told %q", got)
	t.wled(`{"on":true}`)
	got = t.hear()
	t.check(strings.HasPrefix(got, "local turned_on"), "on during a playlist: told %q", got)
	t.wled(`{"on":true,"bri":51,"seg":{"fx":98}}`)
	t.hear()
}
