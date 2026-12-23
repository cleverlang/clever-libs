#!/bin/bash
# r.sh MODE ROUNDS LIBS...
cd "$(dirname "$0")"; m=$1; n=$2; shift 2; L=(); for l in "$@"; do if [[ $l == ref* ]]; then L+=(c:./$l.so); else L+=(k:./$l.so); fi; done
F=(); i=0; for f in $(ls sil/* | LC_ALL=C sort); do case $m in bd) F+=($f,dump/cb$i.lz4b);; fd) F+=($f,dump/cf$i.lz4);; *) F+=($f);; esac; i=$((i+1)); done
[[ -n $ONLY ]] && F=($(printf '%s\n' "${F[@]}" | grep -E "$ONLY"))
$TS ./race $m $n "${F[@]}" -- "${L[@]}"
