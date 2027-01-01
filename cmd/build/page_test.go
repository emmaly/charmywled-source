package main

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
	"sync"
	"testing"
	"time"
)

// clicks presses the update button once it shows.
const clicks = `<script>
const t = setInterval(() => {
	const b = document.getElementById('charmyBtn');
	if (b && !b.classList.contains('hide')) { clearInterval(t); b.click(); }
}, 20);
</script></body>`

// upload is what the light was sent.
type upload struct {
	name, skip string
	body       []byte
}

// TestPage runs the patched page in a browser, against a made-up light that
// has Charmy 0.9.0.
func TestPage(t *testing.T) {
	chrome, err := exec.LookPath("google-chrome-stable")
	if err != nil {
		t.Skip("no Chrome")
	}
	dir := wledCheckout(t)
	if err := patchWLED("../..", dir, "0.9.0", ""); err != nil {
		t.Fatal(err)
	}
	b, err := os.ReadFile(filepath.Join(dir, updatePage))
	if err != nil {
		t.Fatal(err)
	}
	page, common := string(b), wledFile(t, "wled00/data/common.js")
	if n := strings.Count(page, buildsURL); n != 1 {
		t.Fatalf("the page names %s %d times, not once", buildsURL, n)
	}

	firmware := bytes.Repeat([]byte("firmware"), 1000)
	latest := func(version, path string) string {
		return fmt.Sprintf(`{"version":%q,"files":{"ESP32-C3":{"path":%q,"size":%d}}}`, version, path, len(firmware))
	}
	const file = "charmywled_0.10.0_ESP32-C3.bin"
	const newer = "Charmy 0.10.0 is available. You have 0.9.0."
	const newest = "Charmy 0.9.0 is the newest version."
	const cannot = "Cannot check for updates. Is this device online?"
	const failed = "The download failed. Nothing was changed. Try again."
	for name, c := range map[string]struct {
		latest  string // empty is a 404
		release string
		cut     int  // bytes missing from the download
		click   bool // press the button
		say     string
		button  bool
		sent    bool
	}{
		"newer":         {latest: latest("0.10.0", "0.10.0/"+file), say: newer, button: true},
		"same":          {latest: latest("0.9.0", "0.9.0/x.bin"), say: newest},
		"older":         {latest: latest("0.8.0", "0.8.0/x.bin"), say: newest},
		"other chip":    {latest: latest("0.10.0", "0.10.0/"+file), release: "ESP32-S3", say: "There is no Charmy update for this chip (ESP32-S3)."},
		"offline":       {say: cannot},
		"not JSON":      {latest: "<html>", say: cannot},
		"odd version":   {latest: latest("0.10", "0.10.0/"+file), say: cannot},
		"path outside":  {latest: latest("0.10.0", "https://example.com/x.bin"), say: cannot},
		"install":       {latest: latest("0.10.0", "0.10.0/"+file), click: true, sent: true},
		"cut download":  {latest: latest("0.10.0", "0.10.0/"+file), click: true, cut: 1, say: failed, button: true},
		"lost download": {latest: latest("0.10.0", "0.10.0/gone.bin"), click: true, say: failed, button: true},
	} {
		t.Run(name, func(t *testing.T) {
			t.Parallel()
			if c.release == "" {
				c.release = "ESP32-C3"
			}
			var mu sync.Mutex
			var sent []upload
			mux := http.NewServeMux()
			srv := httptest.NewServer(mux)
			defer srv.Close()
			html := strings.Replace(page, buildsURL, srv.URL+"/fw/", 1)
			if c.click {
				html = strings.Replace(html, "</body>", clicks, 1)
			}
			mux.HandleFunc("GET /update", func(w http.ResponseWriter, _ *http.Request) {
				w.Header().Set("Content-Type", "text/html")
				io.WriteString(w, html)
			})
			mux.HandleFunc("GET /common.js", func(w http.ResponseWriter, _ *http.Request) { w.Write(common) })
			mux.HandleFunc("GET /json/info", func(w http.ResponseWriter, _ *http.Request) {
				json.NewEncoder(w).Encode(map[string]any{"brand": "WLED", "ver": "16.0.1", "vid": 1, "arch": "esp32-c3", "release": c.release})
			})
			mux.HandleFunc("GET /fw/latest.json", func(w http.ResponseWriter, r *http.Request) {
				if c.latest == "" {
					http.NotFound(w, r)
					return
				}
				io.WriteString(w, c.latest)
			})
			mux.HandleFunc("GET /fw/0.10.0/"+file, func(w http.ResponseWriter, _ *http.Request) { w.Write(firmware[c.cut:]) })
			mux.HandleFunc("POST /update", func(w http.ResponseWriter, r *http.Request) {
				var u upload
				if f, h, err := r.FormFile("update"); err == nil {
					u.name = h.Filename
					u.body, _ = io.ReadAll(f)
				}
				u.skip = r.FormValue("skipValidation")
				mu.Lock()
				defer mu.Unlock()
				sent = append(sent, u)
			})

			dom := dumpDOM(t, chrome, srv.URL+"/update")
			mu.Lock()
			defer mu.Unlock()
			if c.sent {
				if len(sent) != 1 || sent[0].name != file || sent[0].skip != "" || !bytes.Equal(sent[0].body, firmware) {
					t.Errorf("the light got %d uploads, not the one file", len(sent))
				}
				return
			}
			if len(sent) != 0 {
				t.Errorf("the light was sent %q, %d bytes", sent[0].name, len(sent[0].body))
			}
			if m := regexp.MustCompile(`id="charmyStatus"[^>]*>([^<]*)`).FindStringSubmatch(dom); m == nil || strings.TrimSpace(m[1]) != c.say {
				t.Errorf("the page says %q, want %q", m, c.say)
			}
			button := regexp.MustCompile(`<button[^>]*id="charmyBtn"[^>]*>[^<]*`).FindString(dom)
			if shown := button != "" && !strings.Contains(button, "hide"); shown != c.button {
				t.Errorf("button %q, want shown %v", button, c.button)
			}
			if c.button && (!strings.HasSuffix(button, ">Update to 0.10.0") || strings.Contains(button, "disabled")) {
				t.Errorf("button %q", button)
			}
			if link := strings.Contains(dom, `href="https://github.com/emmaly/charmywled-source/releases"`); link != (c.say == cannot) {
				t.Errorf("a link to the releases: %v", link)
			}
			if !strings.Contains(dom, `type="file" name="update"`) {
				t.Error("manual upload is gone")
			}
		})
	}
}

// dumpDOM opens url in a browser of its own and gives the page as it ends up.
func dumpDOM(t *testing.T, chrome, url string) string {
	t.Helper()
	ctx, cancel := context.WithTimeout(t.Context(), 30*time.Second)
	defer cancel()
	c := exec.CommandContext(ctx, chrome, "--headless", "--disable-gpu", "--no-first-run",
		"--user-data-dir="+t.TempDir(), "--virtual-time-budget=5000", "--dump-dom", url)
	out, err := c.Output()
	if err != nil {
		t.Fatalf("Chrome: %v", err)
	}
	return string(out)
}
