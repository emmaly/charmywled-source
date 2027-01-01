package coretest

import (
	"encoding/json"
	"reflect"
	"strings"
	"testing"
)

func TestPresets(t *testing.T) {
	for in, want := range map[string]string{
		`{"0":{},"3":{"on":true,"n":"Party","seg":[{"n":"not this","id":0}]},"1":{"n":"Desk"}}`:   `[[3,"Party"],[1,"Desk"]]`,
		"{\"0\":{},\n\"2\":{\"seg\":{\"n\":\"no\"},\"ql\":\"n\",\"n\":\"a \\\"b\\\" {,}\"}   \n}": `[[2,"a \"b\" {,}"]]`,
		"{\"4\":{\"n\":\"\\u00e9\\ud83d\\udca1\\n\\\\\"}}":                                        `[[4,"é💡 \\"]]`,
		`{"5":{"on":true},"251":{"n":"no"},"x":{"n":"no"},"99999999999":{"n":"no"},"6":{"n":""}}`: `[]`,
		`{"7":{"playlist":{"ps":[1,2],"n":"no"},"n":"List"}}`:                                     `[[7,"List"]]`,
		``: `[]`, `{"8":{"n":"cut`: `[]`, `}}}]]]`: `[]`,
	} {
		var g, w any
		out := call(t, "presets", in)
		if err := json.Unmarshal([]byte(out), &g); err != nil {
			t.Fatalf("%s: %v: %s", in, err, out)
		}
		if err := json.Unmarshal([]byte(want), &w); err != nil {
			t.Fatal(err)
		}
		if !reflect.DeepEqual(g, w) {
			t.Errorf("%s\n got %s\nwant %s", in, out, want)
		}
	}
	call(t, "presets", `{"9":{"n":"`+strings.Repeat("long", 500)+`"}}`)
}

func TestHTTPHead(t *testing.T) {
	for in, want := range map[string]string{
		"HTTP/1.1 200 OK\r\nContent-Length: 12\r\nX: y\r\n\r\n":                  "1 200 12 0 0 ",
		"HTTP/1.1 429 Too Many Requests\r\nretry-after: 30\r\n\r\n":              "1 429 -1 30 0 ",
		"HTTP/1.0 202 Accepted\nContent-length:5\n\n":                            "1 202 5 0 0 ",
		"HTTP/1.1 101 Switching Protocols\r\nSec-WebSocket-Accept: abc=\r\n\r\n": "1 101 -1 0 0 abc=",
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n":                  "1 200 -1 0 1 ",
		"HTTP/1.1 200 OK\r\nRetry-After: Fri, 25 Dec 2026\r\n\r\n":               "1 200 -1 0 0 ",
		"HTTP/1.1 200 OK\r\nReport-To: " + strings.Repeat("a", 900) + "\r\n\r\n": "1 200 -1 0 0 ",
		"HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n":                          "2 200 -1 0 0 ",
		"HTTP/2 200\r\n\r\n": "2 0 -1 0 0 ", "SSH-2.0-x\r\n": "2 0 -1 0 0 ", "HTTP/1.1 200 OK\r\n": "0 200 -1 0 0 ",
		"HTTP/1.1 200 OK\r\n" + strings.Repeat("a: b\r\n", 900): "2 200 -1 0 0 ",
	} {
		if got := call(t, "http", in); got != want {
			t.Errorf("%.60q: got %q, want %q", in, got, want)
		}
	}
}
