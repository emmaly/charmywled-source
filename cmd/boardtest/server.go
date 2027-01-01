package main

import (
	"bufio"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/sha1"
	"crypto/tls"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"encoding/pem"
	"errors"
	"fmt"
	"io"
	"log"
	"math/big"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"sync"
	"time"
)

const token = "cwled_1000_TESTLIGHT2_ABCDEFGHIJKLMNOPQRSTUVWX23"

// authority reads the test authority in dir, or makes one.
func authority(dir string) (*x509.Certificate, *ecdsa.PrivateKey, error) {
	certFile, keyFile := filepath.Join(dir, "ca.pem"), filepath.Join(dir, "ca-key.pem")
	if pair, err := tls.LoadX509KeyPair(certFile, keyFile); err == nil {
		key, ok := pair.PrivateKey.(*ecdsa.PrivateKey)
		if !ok {
			return nil, nil, errors.New("the authority's key is not ECDSA")
		}
		return pair.Leaf, key, nil
	}
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return nil, nil, err
	}
	from := time.Now().Add(-48 * time.Hour)
	ca := &x509.Certificate{SerialNumber: big.NewInt(1), Subject: pkix.Name{CommonName: "charmywled board test"},
		NotBefore: from, NotAfter: from.AddDate(0, 1, 0), IsCA: true, BasicConstraintsValid: true, KeyUsage: x509.KeyUsageCertSign}
	der, err := x509.CreateCertificate(rand.Reader, ca, ca, &key.PublicKey, key)
	if err != nil {
		return nil, nil, err
	}
	kb, err := x509.MarshalECPrivateKey(key)
	if err != nil {
		return nil, nil, err
	}
	if err := os.MkdirAll(dir, 0o700); err != nil {
		return nil, nil, err
	}
	if err := os.WriteFile(keyFile, pem.EncodeToMemory(&pem.Block{Type: "EC PRIVATE KEY", Bytes: kb}), 0o600); err != nil {
		return nil, nil, err
	}
	if err := os.WriteFile(certFile, pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: der}), 0o644); err != nil {
		return nil, nil, err
	}
	cert, err := x509.ParseCertificate(der)
	return cert, key, err
}

// standIn is just enough of CharmCrafterLite's side to link one light, which
// it confirms by itself, and to send it commands.
type standIn struct {
	mu      sync.Mutex
	conn    net.Conn
	hello   map[string]any
	reports []map[string]any // the parts of the last report
	results chan map[string]any
	events  chan map[string]any
	up      chan struct{} // gets one for each finished report
}

func (s *standIn) listen(dir, addr string) error {
	ca, caKey, err := authority(dir)
	if err != nil {
		return err
	}
	host, _, err := net.SplitHostPort(addr)
	if err != nil {
		return err
	}
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return err
	}
	leaf := &x509.Certificate{SerialNumber: big.NewInt(time.Now().UnixNano()), Subject: pkix.Name{CommonName: host},
		NotBefore: ca.NotBefore, NotAfter: ca.NotAfter, DNSNames: []string{host}, KeyUsage: x509.KeyUsageDigitalSignature,
		ExtKeyUsage: []x509.ExtKeyUsage{x509.ExtKeyUsageServerAuth}}
	der, err := x509.CreateCertificate(rand.Reader, leaf, ca, &key.PublicKey, caKey)
	if err != nil {
		return err
	}
	mux := http.NewServeMux()
	mux.HandleFunc("POST /api/wled/link", func(w http.ResponseWriter, r *http.Request) {
		fmt.Fprintf(w, `{"code":"TESTTEST","device":"test","interval":1,"url":"https://%s/"}`, addr)
	})
	mux.HandleFunc("POST /api/wled/link/poll", func(w http.ResponseWriter, r *http.Request) {
		fmt.Fprintf(w, `{"channel":"board_test","channel_id":"1000","light":"TESTLIGHT2","token":%q}`, token)
	})
	mux.HandleFunc("DELETE /api/wled/agent", func(w http.ResponseWriter, r *http.Request) { w.WriteHeader(http.StatusNoContent) })
	mux.HandleFunc("GET /wled/agent", s.agent)
	l, err := tls.Listen("tcp", addr, &tls.Config{MinVersion: tls.VersionTLS12, NextProtos: []string{"http/1.1"},
		Certificates: []tls.Certificate{{Certificate: [][]byte{der}, PrivateKey: key}}})
	if err != nil {
		return err
	}
	srv := &http.Server{Handler: mux, ReadHeaderTimeout: 10 * time.Second}
	go func() { log.Fatal(srv.Serve(l)) }()
	return nil
}

func (s *standIn) agent(w http.ResponseWriter, r *http.Request) {
	h, ok := w.(http.Hijacker)
	if !ok || r.Header.Get("Authorization") != "Bearer "+token {
		http.Error(w, "unauthorized", http.StatusUnauthorized)
		return
	}
	sum := sha1.Sum([]byte(r.Header.Get("Sec-Websocket-Key") + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"))
	c, rw, err := h.Hijack()
	if err != nil {
		return
	}
	defer c.Close()
	fmt.Fprintf(c, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",
		base64.StdEncoding.EncodeToString(sum[:]))
	s.mu.Lock()
	s.conn = c
	s.mu.Unlock()
	go func() {
		for s.write(c, `{"type":"ping"}`) == nil {
			time.Sleep(30 * time.Second)
		}
	}()
	for {
		b, err := readFrame(rw.Reader)
		if err != nil {
			return
		}
		var m map[string]any
		if err := json.Unmarshal(b, &m); err != nil {
			log.Printf("not JSON from the light: %v: %q", err, b)
			return
		}
		switch m["type"] {
		case "hello":
			s.mu.Lock()
			s.hello = m
			s.mu.Unlock()
		case "report":
			s.mu.Lock()
			if m["part"] == 1.0 {
				s.reports = nil
			}
			s.reports = append(s.reports, m)
			s.mu.Unlock()
			if m["last"] == true {
				select {
				case s.up <- struct{}{}:
				default:
				}
			}
		case "event":
			s.events <- m
		case "result":
			s.results <- m
		}
	}
}

func (s *standIn) write(c net.Conn, text string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	f := []byte{0x81, byte(len(text))}
	if len(text) > 125 {
		f = binary.BigEndian.AppendUint16([]byte{0x81, 126}, uint16(len(text)))
	}
	_, err := c.Write(append(f, text...))
	return err
}

func (s *standIn) send(text string) error {
	s.mu.Lock()
	c := s.conn
	s.mu.Unlock()
	return s.write(c, text)
}

// readFrame reads one masked frame.
func readFrame(r *bufio.Reader) ([]byte, error) {
	var h [2]byte
	if _, err := io.ReadFull(r, h[:]); err != nil {
		return nil, err
	}
	n := int(h[1] & 0x7f)
	if n == 126 {
		var l [2]byte
		if _, err := io.ReadFull(r, l[:]); err != nil {
			return nil, err
		}
		n = int(binary.BigEndian.Uint16(l[:]))
	}
	if n == 127 || h[1]&0x80 == 0 || h[0] != 0x81 {
		return nil, errors.New("not a masked text frame")
	}
	b := make([]byte, 4+n)
	if _, err := io.ReadFull(r, b); err != nil {
		return nil, err
	}
	for i := range b[4:] {
		b[4+i] ^= b[i%4]
	}
	return b[4:], nil
}
