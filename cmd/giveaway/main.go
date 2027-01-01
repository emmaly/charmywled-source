// Command giveaway checks that a light holds nothing about its owner, before it
// is given away. It reads the light's whole flash over USB and changes nothing.
//
//	go run ./cmd/giveaway -port /dev/ttyACM0
//
// Reset the light first, wait for the Wi-Fi network WLED-AP, then plug it in. It
// asks for what to look for, such as your Wi-Fi password, and never prints it.
// It needs esptool.
package main

import (
	"bufio"
	"bytes"
	"flag"
	"fmt"
	"log"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
)

var (
	token = regexp.MustCompile(`cwled_[0-9]+_[A-Z0-9]+_[A-Z0-9]{20,}`)
	ssid  = regexp.MustCompile(`"ssid":"([^"]+)"`)
	psk   = regexp.MustCompile(`"psk":"([^"]+)"`)
	leds  = regexp.MustCompile(`"led":\{"total":([0-9]+)`)
)

func main() {
	log.SetFlags(0)
	port := flag.String("port", "", "the light's USB port")
	file := flag.String("file", "", "check a flash dump instead of a light")
	flag.Parse()
	if (*port == "") == (*file == "") || flag.NArg() > 0 {
		flag.Usage()
		os.Exit(2)
	}
	words := ask()
	b, err := read(*port, *file)
	if err != nil {
		log.Fatal(err)
	}
	found := look(b, words)
	for _, f := range found {
		fmt.Println("FOUND", f)
	}
	if m := leds.FindSubmatch(b); m != nil {
		fmt.Printf("The LED setup is there: %s LEDs.\n", m[1])
	} else {
		fmt.Println("No LED setup was found, so the lights may not work until it is entered in WLED.")
	}
	if len(found) > 0 {
		log.Fatal("Do not give this light away yet. Reset it again, wait for WLED-AP, and check again.")
	}
	fmt.Printf("Nothing was found in %d bytes. This light is ready to give away.\n", len(b))
}

// look returns what is in a dump that should not be, without quoting it.
func look(b []byte, words []string) []string {
	var found []string
	for i, w := range words {
		if n := bytes.Count(b, []byte(w)); n > 0 {
			found = append(found, fmt.Sprintf("thing %d that you typed, %d times", i+1, n))
		}
	}
	if n := len(token.FindAll(b, -1)); n > 0 {
		found = append(found, fmt.Sprintf("a Charmy link, %d times", n))
	}
	n := 0
	for _, m := range ssid.FindAllSubmatch(b, -1) {
		if string(m[1]) != "WLED-AP" {
			n++
		}
	}
	if n > 0 {
		found = append(found, fmt.Sprintf("a saved Wi-Fi name, %d times", n))
	}
	n = 0
	for _, m := range psk.FindAllSubmatch(b, -1) {
		if string(m[1]) != "wled1234" && strings.Trim(string(m[1]), "*") != "" {
			n++
		}
	}
	if n > 0 {
		found = append(found, fmt.Sprintf("a saved Wi-Fi password, %d times", n))
	}
	return found
}

// ask reads the things to look for, without showing them where stty works.
func ask() []string {
	fmt.Println("Type each thing to look for and press Enter: every Wi-Fi name and password this")
	fmt.Println("light has had, and your channel name. What you type is not shown. Press Enter on")
	fmt.Println("an empty line when done.")
	echo := func(arg string) {
		c := exec.Command("stty", arg)
		c.Stdin = os.Stdin
		_ = c.Run() // without it, what is typed shows
	}
	echo("-echo")
	defer echo("echo")
	var words []string
	in := bufio.NewScanner(os.Stdin)
	for in.Scan() && in.Text() != "" {
		if len(in.Text()) < 4 {
			fmt.Println("  too short to look for, left out")
			continue
		}
		words = append(words, in.Text())
		fmt.Printf("  thing %d noted\n", len(words))
	}
	return words
}

func read(port, file string) ([]byte, error) {
	if file != "" {
		return os.ReadFile(file)
	}
	dir, err := os.MkdirTemp("", "giveaway")
	if err != nil {
		return nil, err
	}
	defer os.RemoveAll(dir)
	name := filepath.Join(dir, "flash.bin")
	fmt.Println("Reading the light. This takes a minute or two.")
	c := exec.Command("esptool", "--port", port, "-b", "460800", "read-flash", "0", "ALL", name)
	if out, err := c.CombinedOutput(); err != nil {
		return nil, fmt.Errorf("esptool could not read the light: %w\n%s", err, out)
	}
	b, err := os.ReadFile(name)
	if err == nil && len(b) < 1<<20 {
		err = fmt.Errorf("only %d bytes were read", len(b))
	}
	return b, err
}
