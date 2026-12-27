package cleverpq

// The static library of the target, in lib/<target>/: `make lib` builds and copies it there in a
// repository checkout; the modules tools/ffi/ship.py packages carry it.

/*
#cgo darwin,arm64 LDFLAGS: -L${SRCDIR}/lib/darwin-arm64 -lclv_pq
#cgo linux,amd64 LDFLAGS: -L${SRCDIR}/lib/linux-x86_64 -lclv_pq
#cgo linux,arm64 LDFLAGS: -L${SRCDIR}/lib/linux-arm64 -lclv_pq
*/
import "C"
