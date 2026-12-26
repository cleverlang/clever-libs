package clevercsv

// How to link: the header and the static libraries of tools/ffi/ship.py are in this directory. In
// the repository the header is in include/, and CGO_LDFLAGS says where the library is.

/*
#cgo CFLAGS: -I${SRCDIR} -I${SRCDIR}/../../include
#cgo darwin,arm64 LDFLAGS: -L${SRCDIR}/lib/darwin-arm64
#cgo linux,amd64 LDFLAGS: -L${SRCDIR}/lib/linux-x86_64
#cgo linux,arm64 LDFLAGS: -L${SRCDIR}/lib/linux-arm64
#cgo LDFLAGS: -lclever_csv
#include "clever_csv.h"
*/
import "C"
