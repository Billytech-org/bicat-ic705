// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Sources: docs/rewrite/patcher/SPEC.md section 13 (conformance interface), 11 (refusals), 12 (report names).

// Command bicatpatch: the same command line as `python3 -m bicatpatch`.
//
//	bicatpatch apply IN.dat PATCH.json OUT.dat [--report R.json]
//	bicatpatch verify FILE.dat [--patch PATCH.json]
//	bicatpatch info FILE.dat [--json]
//	bicatpatch make OFFICIAL.dat NEW_IMAGE.bin OUT.json [--name N] [--description D] [--no-bootkey | --bootstrap B.bin]
//
// make adds the frozen B-ICAT boot-key bootstrap section by default (owner decision 2026-12-08,
// docs/rewrite/bootkey/DESIGN.md), as `python3 -m bicatpatch make` does: --no-bootkey for none, --bootstrap for
// another 64 KiB block.
//
// Exit status: 0 ok, 1 refused ("REFUSED <CLASS>" on stdout), 2 usage, 3 I/O error.
package main

import (
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"

	bp "bicat/bicatpatch"
)

func usage() int {
	fmt.Fprintln(os.Stderr, "usage: bicatpatch apply IN.dat PATCH.json OUT.dat [--report R.json]\n"+
		"       bicatpatch verify FILE.dat [--patch PATCH.json]\n"+
		"       bicatpatch info FILE.dat [--json]\n"+
		"       bicatpatch make OFFICIAL.dat NEW_IMAGE.bin OUT.json [--name N] [--description D] [--no-bootkey | --bootstrap B.bin]\n"+
		"         (make adds the B-ICAT boot-key bootstrap by default)")
	return 2
}

// split separates positional arguments from --flag value pairs (and bare --json).
func split(args []string, valued map[string]bool) ([]string, map[string]string, bool) {
	var pos []string
	flags := map[string]string{}
	for i := 0; i < len(args); i++ {
		a := args[i]
		if len(a) > 2 && a[:2] == "--" {
			if valued[a] {
				if i+1 >= len(args) {
					return nil, nil, false
				}
				flags[a] = args[i+1]
				i++
			} else {
				flags[a] = ""
			}
			continue
		}
		pos = append(pos, a)
	}
	return pos, flags, true
}

func fail(err error) int {
	if r := bp.AsRefusal(err); r != nil {
		fmt.Printf("REFUSED %s\n", r.Class)
		fmt.Fprintf(os.Stderr, "  %s\n", r.Message)
		return 1
	}
	fmt.Fprintf(os.Stderr, "ERROR %v\n", err)
	return 3
}

func writeReport(path string, r *bp.Report) {
	if path == "" {
		return
	}
	b, _ := json.Marshal(r)
	os.WriteFile(path, b, 0o644)
}

func main() { os.Exit(run(os.Args[1:])) }

func run(args []string) int {
	if len(args) < 1 {
		return usage()
	}
	pos, flags, ok := split(args[1:], map[string]bool{"--report": true, "--patch": true, "--name": true, "--description": true, "--bootstrap": true})
	if !ok {
		return usage()
	}
	switch args[0] {
	case "apply":
		if len(pos) != 3 {
			return usage()
		}
		r := bp.NewReport()
		res, err := bp.ApplyFile(pos[0], pos[1], pos[2], r)
		writeReport(flags["--report"], r)
		if err != nil {
			return fail(err)
		}
		fmt.Printf("OK %s  %d bytes  MD5 %s  (packed image %d bytes)\n", pos[2], len(res.Output), r.Get("output_md5"), r.Get("out_packed_len"))
		return 0
	case "info":
		if len(pos) != 1 {
			return usage()
		}
		data, err := os.ReadFile(pos[0])
		if err != nil {
			return fail(err)
		}
		r := bp.NewReport()
		_, _, err = bp.Info(data, r)
		if _, j := flags["--json"]; j {
			b, _ := json.Marshal(r)
			fmt.Println(string(b))
		} else {
			for _, k := range r.Keys() {
				fmt.Printf("%-20s %v\n", k, r.Get(k))
			}
		}
		if err != nil {
			return fail(err)
		}
		return 0
	case "verify":
		if len(pos) != 1 {
			return usage()
		}
		data, err := os.ReadFile(pos[0])
		if err != nil {
			return fail(err)
		}
		return verify(data, flags["--patch"])
	case "make":
		if len(pos) != 3 {
			return usage()
		}
		dat, err := os.ReadFile(pos[0])
		if err != nil {
			return fail(err)
		}
		img, err := os.ReadFile(pos[1])
		if err != nil {
			return fail(err)
		}
		_, noKey := flags["--no-bootkey"]
		bootPath, hasBoot := flags["--bootstrap"]
		if noKey && hasBoot {
			return usage()
		}
		var boot []byte
		if hasBoot {
			if boot, err = os.ReadFile(bootPath); err != nil {
				return fail(err)
			}
		} else if !noKey { // the default: the frozen boot key
			c, err := bp.OpenContainer(dat)
			if err != nil {
				return fail(err)
			}
			if boot, err = bp.BootkeyBootstrap(c.Bootstrap()); err != nil {
				return fail(err)
			}
		}
		mp, err := bp.MakePatch(dat, img, bp.MakeOptions{Name: flags["--name"], Description: flags["--description"], Bootstrap: boot,
			InputFile: filepath.Base(pos[0])}) // the file it was made from (as the Python CLI)
		if err != nil {
			return fail(err)
		}
		if err := bp.WriteAtomic(pos[2], mp.JSON()); err != nil {
			return fail(err)
		}
		bs := "no bootstrap section"
		if mp.Bootstrap != nil {
			bs = fmt.Sprintf("bootstrap section %d ops -> %s", len(mp.Bootstrap.Ops), mp.Bootstrap.OutputMD5)
			if mp.Bootstrap.OutputMD5 == bp.FrozenBootMD5 {
				bs += " (B-ICAT boot key, frozen)"
			}
		}
		fmt.Printf("OK %s  %d ops  output MD5 %s  %s\n", pos[2], len(mp.Ops), mp.OutputMD5, bs)
		return 0
	}
	return usage()
}

func verify(data []byte, patchPath string) int {
	r := bp.NewReport()
	_, _, err := bp.Info(data, r)
	if err != nil {
		return fail(err)
	}
	md5 := r.Get("in_container_md5").(string)
	img := r.Get("main_md5").(string)
	fmt.Printf("container OK  %d bytes  MD5 %s  P=%d U=%d  image MD5 %s\n", len(data), md5, r.Get("in_packed_len"), r.Get("in_image_len"), img)
	if patchPath == "" {
		return 0
	}
	pdata, err := os.ReadFile(patchPath)
	if err != nil {
		return fail(err)
	}
	p, err := bp.ParsePatch(pdata)
	if err != nil {
		return fail(err)
	}
	if md5 == p.OutputMD5 {
		if img != p.OutputMainMD5 {
			return fail(&bp.Refusal{Class: bp.PatchedMainMD5, Message: "file has the output MD5 but image MD5 " + img + ", patch says " + p.OutputMainMD5})
		}
		fmt.Println("this is the patch's output file (output.md5 and output.main_md5 match)")
		return 0
	}
	if md5 != p.InputMD5 {
		return fail(&bp.Refusal{Class: bp.InputMD5, Message: "file MD5 " + md5 + " is neither the patch's input (" + p.InputMD5 + ") nor its output (" + p.OutputMD5 + ")"})
	}
	res, err := bp.RunPatch(p, data, nil)
	if err != nil {
		return fail(err)
	}
	fmt.Printf("patch applies: output would be %d bytes, MD5 %s\n", len(res.Output), res.Report.Get("output_md5"))
	return 0
}
