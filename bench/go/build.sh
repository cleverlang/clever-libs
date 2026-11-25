#!/usr/bin/env bash
# Builds wireguard-go's side: a verbatim copy of golang.zx2c4.com/wireguard (module cache in
# out/, checked by Go against its checksum database) plus bench/go/zz_bench.go in its package
# `device`, as a C archive OUTDIR/libwggo.a.
#   bench/go/build.sh OUTDIR
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; dst=$(cd "$1" && pwd)
export GOPATH="$root/out/gopath" GOCACHE="$root/out/gocache" GOFLAGS=-modcacherw CGO_ENABLED=1 GOARM64=v8.2
ver=v0.0.0-20261024220952-b3bc704ef0ee
mod="$GOPATH/pkg/mod/golang.zx2c4.com/wireguard@$ver"
if [[ ! -d $mod ]]; then (mkdir -p "$root/out/fetch-go" && cd "$root/out/fetch-go" && { [[ -f go.mod ]] || go mod init fetchgo; } && go get "golang.zx2c4.com/wireguard@$ver"); fi
w="$root/out/go"
rm -rf "$w"; mkdir -p "$w/main"
cp -R "$mod" "$w/wireguard"; chmod -R u+w "$w/wireguard"
cp "$root/bench/go/zz_bench.go" "$w/wireguard/device/zz_bench.go"
cp "$root/bench/go/main.go" "$w/main/"
cd "$w/main"
cat > go.mod <<M
module wggo
go 1.25
require golang.zx2c4.com/wireguard v0.0.0
replace golang.zx2c4.com/wireguard => ../wireguard
M
go mod tidy > /dev/null 2>&1 || go mod tidy
go build -buildmode=c-archive -o "$dst/libwggo.a" .
echo "built $dst/libwggo.a (wireguard-go $ver, $(go version))"
