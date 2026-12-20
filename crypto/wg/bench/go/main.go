// wireguard-go behind a C API (a c-archive): each function loops inside Go, so cgo's call
// cost is paid once per measurement.
package main

import "C"
import (
	"unsafe"

	"golang.zx2c4.com/wireguard/device"
)

//export go_bench_handshake
func go_bench_handshake(n C.ulonglong, stage C.uint) C.ulonglong {
	return C.ulonglong(device.BenchHandshake(int(n), int(stage)))
}

//export go_bench_transport
func go_bench_transport(size, n C.ulonglong, what C.uint) C.ulonglong {
	return C.ulonglong(device.BenchTransport(int(size), int(n), int(what)))
}

//export go_replay_verdicts
func go_replay_verdicts(c *C.ulonglong, n C.ulonglong, out *C.uchar) {
	device.ReplayVerdicts(unsafe.Slice((*uint64)(unsafe.Pointer(c)), int(n)), unsafe.Slice((*byte)(unsafe.Pointer(out)), int(n)))
}

//export go_bench_replay
func go_bench_replay(c *C.ulonglong, n, reps C.ulonglong) C.ulonglong {
	return C.ulonglong(device.BenchReplay(unsafe.Slice((*uint64)(unsafe.Pointer(c)), int(n)), int(reps)))
}

//export go_bench_mac
func go_bench_mac(n C.ulonglong, what C.uint) C.ulonglong {
	return C.ulonglong(device.BenchMac(int(n), int(what)))
}

func main() {}
