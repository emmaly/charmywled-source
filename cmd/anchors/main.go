// Command anchors writes usermod/anchors.cpp: the public root certificates the
// light trusts. They are the roots of the authorities Cloudflare issues from,
// since ch.army is behind it. Each is pinned here by its SHA-256 fingerprint,
// and read from the system's certificate store.
//
//	go run ./cmd/anchors > usermod/anchors.cpp
package main

import (
	"bufio"
	"crypto/ecdsa"
	"crypto/rsa"
	"crypto/sha256"
	"crypto/x509"
	"encoding/hex"
	"encoding/pem"
	"flag"
	"fmt"
	"io"
	"log"
	"os"
)

var roots = []struct{ name, sha256 string }{
	{"GTS Root R1", "d947432abde7b7fa90fc2e6b59101b1280e0e1c7e4e40fa3c6887fff57a7f4cf"},
	{"GTS Root R4", "349dfa4058c5e263123b398ae795573c4e1313c83fe68f93556cd5e8031b3c7d"},
	{"ISRG Root X1", "96bcec06264976f37460779acf28c5a7cfe8a3c0aae11a8ffcee05c0bddf08c6"},
	{"ISRG Root X2", "69729b8e15a86efc177a57afb7171dfc64add28c2fca8cf1507e34453ccb1470"},
	{"SSL.com TLS ECC Root CA 2022", "c32ffd9f46f936d16c3673990959434b9ad60aafbb9e7cf33654f144cc1ba143"},
	{"SSL.com TLS RSA Root CA 2022", "8faf7d2e2cb4709bb8e0b33666bf75a5dd45b5de480f8ea8d4bfe6bebc17f2ed"},
	{"Sectigo Public Server Authentication Root E46", "c90f26f0fb1b4018b22227519b5ca2b53e2ca5b3be5cf18efe1bef47380c5383"},
	{"Sectigo Public Server Authentication Root R46", "7bb647a62aeeac88bf257aa522d01ffea395e0ab45c73f93f65654ec38f25a06"},
}

func main() {
	log.SetFlags(0)
	store := flag.String("store", "/etc/ssl/certs/ca-certificates.crt", "PEM file with the public roots")
	dev := flag.String("dev", "", "PEM file of a test authority to trust as well; never for a light that is given away")
	flag.Parse()
	byPrint := map[string]*x509.Certificate{}
	for _, c := range read(*store) {
		sum := sha256.Sum256(c.Raw)
		byPrint[hex.EncodeToString(sum[:])] = c
	}
	var use []*x509.Certificate
	for _, r := range roots {
		c := byPrint[r.sha256]
		if c == nil {
			log.Fatalf("%s is not in %s with the pinned fingerprint", r.name, *store)
		}
		use = append(use, c)
	}
	if *dev != "" {
		use = append(use, read(*dev)...)
	}
	w := bufio.NewWriter(os.Stdout)
	write(w, use)
	if err := w.Flush(); err != nil {
		log.Fatal(err)
	}
}

func read(name string) []*x509.Certificate {
	b, err := os.ReadFile(name)
	if err != nil {
		log.Fatal(err)
	}
	var out []*x509.Certificate
	for {
		var p *pem.Block
		if p, b = pem.Decode(b); p == nil {
			return out
		}
		c, err := x509.ParseCertificate(p.Bytes)
		if err != nil {
			continue // some old roots are not ones Go reads
		}
		out = append(out, c)
	}
}

func write(w io.Writer, certs []*x509.Certificate) {
	fmt.Fprint(w, "// Written by cmd/anchors. Do not edit.\n#include \"anchors.h\"\n\nnamespace charmy {\nnamespace {\n")
	var table string
	for i, c := range certs {
		fmt.Fprintf(w, "// %s, to %s\n", c.Subject.CommonName, c.NotAfter.Format("2006-01-02"))
		array(w, fmt.Sprintf("kName%d", i), c.RawSubject)
		key := ""
		switch k := c.PublicKey.(type) {
		case *rsa.PublicKey:
			array(w, fmt.Sprintf("kMod%d", i), k.N.Bytes())
			array(w, fmt.Sprintf("kExp%d", i), []byte{byte(k.E >> 16), byte(k.E >> 8), byte(k.E)})
			key = fmt.Sprintf("{BR_KEYTYPE_RSA, {.rsa = {P(kMod%d), sizeof kMod%d, P(kExp%d), sizeof kExp%d}}}", i, i, i, i)
		case *ecdsa.PublicKey:
			curve := map[string]string{"P-256": "secp256r1", "P-384": "secp384r1"}[k.Params().Name]
			point, err := k.Bytes()
			if curve == "" || err != nil {
				log.Fatalf("%s: a curve the light does not read", c.Subject.CommonName)
			}
			array(w, fmt.Sprintf("kPoint%d", i), point)
			key = fmt.Sprintf("{BR_KEYTYPE_EC, {.ec = {BR_EC_%s, P(kPoint%d), sizeof kPoint%d}}}", curve, i, i)
		default:
			log.Fatalf("%s: a key the light does not read", c.Subject.CommonName)
		}
		table += fmt.Sprintf("    {{P(kName%d), sizeof kName%d}, BR_X509_TA_CA, %s},\n", i, i, key)
	}
	fmt.Fprintf(w, "// BearSSL's type is not const, but it does not write to these.\n"+
		"constexpr unsigned char* P(const unsigned char* p) { return const_cast<unsigned char*>(p); }\n}  // namespace\n\n"+
		"const br_x509_trust_anchor kAnchors[] = {\n%s};\nconst size_t kAnchorCount = %d;\n\n}  // namespace charmy\n", table, len(certs))
}

func array(w io.Writer, name string, b []byte) {
	fmt.Fprintf(w, "const unsigned char %s[] = {", name)
	for i, v := range b {
		if i%20 == 0 {
			fmt.Fprint(w, "\n    ")
		}
		fmt.Fprintf(w, "%d,", v)
	}
	fmt.Fprint(w, "\n};\n")
}
