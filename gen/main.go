// gen writes reference vectors for the tests with Go's compress packages.
// usage: cd gen && go run . > ../testdata/vectors.txt
//        cd gen && go run . check < report.txt
package main

import (
	"bufio"
	"bytes"
	"compress/flate"
	"compress/gzip"
	"compress/zlib"
	"encoding/hex"
	"fmt"
	"io"
	"os"
	"strings"
)

func h(b []byte) string {
	if len(b) == 0 {
		return "-"
	}
	return hex.EncodeToString(b)
}

func sample(n int) []byte {
	words := []string{"tile ", "frame ", "screen ", "core ", "pixel ", "row "}
	var b bytes.Buffer
	for i := 0; b.Len() < n; i++ {
		b.WriteString(words[(i*7+i/3)%len(words)])
		b.WriteByte(byte(i))
	}
	return b.Bytes()[:n]
}

func raw(data []byte, level int) []byte {
	var b bytes.Buffer
	w, _ := flate.NewWriter(&b, level)
	w.Write(data)
	w.Close()
	return b.Bytes()
}

func zl(data []byte, level int) []byte {
	var b bytes.Buffer
	w, _ := zlib.NewWriterLevel(&b, level)
	w.Write(data)
	w.Close()
	return b.Bytes()
}

func gz(data []byte, level int) []byte {
	var b bytes.Buffer
	w, _ := gzip.NewWriterLevel(&b, level)
	w.Write(data)
	w.Close()
	return b.Bytes()
}

func decode(format string, data []byte) ([]byte, error) {
	var r io.Reader
	var err error
	switch format {
	case "raw":
		r = flate.NewReader(bytes.NewReader(data))
	case "zlib":
		r, err = zlib.NewReader(bytes.NewReader(data))
	default:
		r, err = gzip.NewReader(bytes.NewReader(data))
	}
	if err != nil {
		return nil, err
	}
	return io.ReadAll(r)
}

func check() {
	in := bufio.NewScanner(os.Stdin)
	in.Buffer(make([]byte, 1<<20), 1<<24)
	bad := 0
	seen := 0
	for in.Scan() {
		f := strings.Fields(in.Text())
		if len(f) != 3 {
			continue
		}
		seen++
		packed, _ := hex.DecodeString(f[1])
		want, _ := hex.DecodeString(f[2])
		got, err := decode(f[0], packed)
		if err != nil || !bytes.Equal(got, want) {
			fmt.Println("mismatch", f[0], err)
			bad++
		}
	}
	fmt.Printf("%d checked, %d wrong\n", seen, bad)
	if bad > 0 || seen == 0 {
		os.Exit(1)
	}
}

func main() {
	if len(os.Args) > 1 && os.Args[1] == "check" {
		check()
		return
	}
	for _, n := range []int{0, 1, 100, 5000, 70000} {
		data := sample(n)
		for _, level := range []int{1, 9} {
			fmt.Println("raw", level, h(raw(data, level)), h(data))
			fmt.Println("zlib", level, h(zl(data, level)), h(data))
			fmt.Println("gzip", level, h(gz(data, level)), h(data))
		}
	}
	two := append(gz([]byte("first member "), 6), gz([]byte("second member"), 6)...)
	fmt.Println("members", h(two), h([]byte("first member second member")))
	whole := zl(sample(3000), 6)
	fmt.Println("cut", h(whole[:len(whole)/2]))
	damaged := append([]byte{}, whole...)
	damaged[len(damaged)/2] ^= 0xff
	damaged[len(damaged)/2+1] ^= 0x55
	fmt.Println("damaged", h(damaged))
	fmt.Println("trailing", h(append(raw(sample(500), 1), 1, 2, 3, 4)), h(sample(500)))
}
