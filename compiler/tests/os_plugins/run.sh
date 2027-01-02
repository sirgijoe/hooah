#!/bin/sh
# The plugins that reach the operating system, against the real one on Linux or macOS (the Windows twin is run.ps1). Unit tests on the
# fakes: plugins/<name>/tests/all.hua. Works only in a temporary folder and on 127.0.0.1.
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/os_plugins/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
D=compiler/tests/os_plugins
export HUA_PLUGIN_ROOT="$ROOT/plugins"
T=$(mktemp -d); T=$(cd "$T" && pwd -P); fail=0
trap 'rm -rf "$T"' EXIT
bad() { echo "FAIL os_plugins: $1"; fail=1; }
build() { ./hua.sh build "$D/$1.hua" -o "$T/$1" >"$T/build" 2>&1 || bad "$1 does not build: $(tail -5 "$T/build")"; }
# compare <name> <arguments>: what the program printed must start with <name>.expected
compare() {
  _n=$1; shift
  "$T/$_n" "$@" >"$T/$_n.txt" 2>&1
  head -n "$(wc -l < "$D/$_n.expected")" "$T/$_n.txt" | cmp -s - "$D/$_n.expected" || bad "$_n printed: $(cat "$T/$_n.txt")"
}

# dns: a server on this computer (wrong, cut, forged, late and missing answers, UDP and TCP); then the servers this computer names
build dns_server; build dns_real
compare dns_real "$T/dns_server"
tail -1 "$T/dns_real.txt" | grep -Eqx 'this computer: (true|this computer names no DNS server)' || bad "the DNS servers of this computer: $(tail -1 "$T/dns_real.txt")"

# watch: a tour of every kind of change (a link that leads out of the folder is not followed), then random changes followed to the end
build watch_real; build watch_random
mkdir -p "$T/base/outside" "$T/base/w"; ln -s "$T/base/outside" "$T/base/w/link"
compare watch_real "$T/base"
for seed in 1 2 3; do
  mkdir "$T/r$seed"
  r=$("$T/watch_random" "$T/r$seed" $seed 20 2>&1); [ "$r" = ok ] || bad "watch_random: $r"
done

mkdir "$T/late"; build watch_late
r=$("$T/watch_late" "$T/late" 2>&1)
[ "$r" = "$(printf 'huge limit: late\nhuge limit: late\nhuge limit: late')" ] || bad "watch_late: $r"

# tar: archives of this system's tar are taken apart, and it takes apart ours; links are named and not made, a name that leads out is refused
build tar_real
if command -v tar >/dev/null 2>&1; then
  export COPYFILE_DISABLE=1   # macOS: no ._ files
  mkdir "$T/tar"; R="$T/tar_real"
  (
    cd "$T/tar" || exit 1
    want() { [ "$1" = "$2" ] || echo "$3: $1"; }
    want "$("$R" tree src)" made tree
    want "$("$R" pack src ours.tar)" "skipped " pack; "$R" pack src ours.tar.gz >/dev/null
    mkdir o1 o2; tar -xf ours.tar -C o1; tar -xzf ours.tar.gz -C o2
    u=$(printf '\303\274ber \346\227\245\346\234\254.txt')   # the name as the tree has it, `ü` as one character
    LC_ALL=C grep -qF "$u" ours.tar || echo "ours.tar does not hold the name as it is on the disk"
    # the tar of macOS writes `ü` as `u` and a mark, also from its own archives: the name is put back, and then all must be the same
    if [ "$(uname)" = Darwin ]; then for d in o1 o2; do mv "$d/$(printf 'u\314\210ber \346\227\245\346\234\254.txt')" "$d/$u"; done; fi
    want "$("$R" same src o1)" "same, 9 names" "ours taken apart by tar"
    want "$("$R" same src o2)" "same, 9 names" "ours.tar.gz taken apart by tar"
    n=0
    for f in pax gnu gnutar; do   # GNU tar calls it gnu, the tar of macOS gnutar
      tar --format=$f -cf $f.tar -C src . 2>/dev/null || continue
      n=$((n + 1)); tar --format=$f -czf $f.tar.gz -C src .
      want "$("$R" extract $f.tar x$f)" "6 files, 3 folders, skipped " "$f"
      want "$("$R" same src x$f)" "same, 9 names" "$f"
      "$R" extract $f.tar.gz z$f >/dev/null; want "$("$R" same src z$f)" "same, 9 names" "$f.gz"
    done
    [ $n = 2 ] || echo "only $n formats of tar were tried"
    mkdir l; echo 1 >l/one; echo 2 >l/run; chmod +x l/run; ln -s one l/sym; ln l/one l/hard
    tar -cf links.tar -C l one run sym hard
    want "$("$R" extract links.tar lx)" "2 files, 0 folders, skipped hard sym" links
    [ -x lx/run ] && [ ! -x lx/one ] && [ ! -e lx/sym ] && [ ! -e lx/hard ] || echo "links: $(ls -l lx)"
    want "$("$R" pack l l.tar)" "skipped sym" "pack a link"
    echo x >out; mkdir e; (cd e && tar -cPf ../evil.tar ../l/one ../out)
    want "$("$R" extract evil.tar ex)" "failed: the name \`../l/one\` leads out of the folder" evil
    [ ! -e ex ] || echo "evil: a folder was made"
  ) >"$T/o" 2>&1
  [ -s "$T/o" ] && bad "tar: $(cat "$T/o")"
else echo "note os_plugins: no tar here; the comparison is skipped"; fi

# sysinfo: against what the tools of this system say; the free memory and disk only for sense (they move)
build sysinfo_real
( cd "$D" && "$T/sysinfo_real" run.sh ) >"$T/o" 2>&1
if [ "$(uname)" = Darwin ]; then
  echo os=macos; echo "version=$(sw_vers -productVersion)"; echo "arch=$(uname -m)"; echo "cpus=$(sysctl -n hw.logicalcpu)"; echo "cores=$(sysctl -n hw.physicalcpu)"; [ "$(sysctl -n hw.optional.arm64 2>/dev/null)" != 1 ] || echo "gpu=$(sysctl -n machdep.cpu.brand_string): unknown"; echo "memory=$(sysctl -n hw.memsize)"; echo sys_os=macos
else
  echo os=linux; echo "version=$(. /etc/os-release; echo "$PRETTY_NAME")"; echo "arch=$(uname -m | sed 's/aarch64/arm64/')"; echo "cpus=$(nproc)"; c=$(awk '/^Cpus_allowed_list:/ { n = split($2, part, ","); for (i = 1; i <= n; i++) { m = split(part[i], r, "-"); for (k = r[1]; k <= r[m]; k++) print k } }' /proc/self/status | while read -r n; do cat /sys/devices/system/cpu/cpu$n/topology/core_cpus_list 2>/dev/null; done | sort -u | wc -l); [ "$c" = 0 ] || echo "cores=$((c))"; echo "memory=$(($(sed -n 's/^MemTotal: *\([0-9]*\).*/\1/p' /proc/meminfo) * 1024))"; echo sys_os=linux
fi >"$T/want"
printf '%s\n' "host=$(hostname)" odd= file=read "missing=there is no \`no such folder/x\`" inside=read "outside=no access to \`..\`" >>"$T/want"
while IFS= read -r l; do grep -qxF -e "$l" "$T/o" || bad "sysinfo_real: expected $l in: $(cat "$T/o")"; done <"$T/want"

# serial: the real code against a pseudo-terminal, serial_peer.c at the other end. macOS: only that the shim builds (the program above it
# was never run there). Without hardware nothing here shows that a real port takes a setting or moves a line.
build serial_real
CCS=$(command -v cc || command -v gcc || command -v clang)
# serial <program> <part>: every line it prints must start with ok
serial() {
  "$T/serial_peer" "$1" "$2" >"$T/o" 2>"$T/e" && grep -q '^ok ' "$T/o" && ! grep -qv '^ok ' "$T/o" || bad "serial $2 ($(basename "$1")): $(cat "$T/o"; head -8 "$T/e")"
}
if [ "$(uname)" = Linux ]; then
  if [ -n "$CCS" ] && "$CCS" -std=gnu11 -Wall -Wextra -Werror "$D/serial_peer.c" -o "$T/serial_peer" 2>"$T/e"; then
    for part in talk flow events unplug stall open; do serial "$T/serial_real" $part; done
  else bad "serial_peer.c does not build: $(head -3 "$T/e")"; fi
fi

# notify: a stand-in for notify-send writes down what it was given; without one the plugin says so. macOS: only that the script compiles
build notify_real
if [ "$(uname)" = Linux ]; then
  mkdir "$T/bin" "$T/none"
  printf '#!/bin/sh\nprintf "[%%s]" "$@" >"%s/given"\n[ "$4" != no ] || { echo "no server" >&2; exit 1; }\n' "$T" >"$T/bin/notify-send"; chmod +x "$T/bin/notify-send"
  r=$(PATH="$T/bin:$PATH" "$T/notify_real" "My app" '-t $(id)' 'a & <b>
"c" ü' 2>&1)
  [ "$r" = shown ] || bad "notify_real: $r"
  [ "$(cat "$T/given")" = '[--app-name=My app][--][-t $(id)][a &amp; &lt;b&gt;
"c" ü]' ] || bad "notify-send was given $(cat "$T/given")"
  r=$(PATH="$T/bin:$PATH" "$T/notify_real" a t no 2>&1); [ "$r" = "failed: no server" ] || bad "notify_real, refused: $r"
  r=$(PATH="$T/none" "$T/notify_real" a t b 2>&1); [ "$r" = "failed: the program notify-send is not here (package libnotify-bin or libnotify)" ] || bad "notify_real, missing: $r"
elif [ "$(uname)" = Darwin ]; then
  osacompile -o "$T/n.scpt" -e 'on run argv' -e 'display notification (item 2 of argv) with title (item 1 of argv) subtitle (item 3 of argv)' -e 'end run' 2>"$T/e" || bad "the script of notify: $(cat "$T/e")"
fi

# Linux: the C under the sanitizers (with the leak check), and compiled for the other systems (macOS needs Apple's headers)
defines() { sed -n 's/.*"defines":\[\([^]]*\)\].*/\1/p' "plugins/$1/plugin.json" | tr -d '"' | tr ',' '\n' | sed '/^$/d; s/^/-D/' | tr '\n' ' '; }
if [ "$(uname)" = Linux ]; then
  CCB=$(command -v cc || command -v gcc || command -v clang)
  if [ -n "$CCB" ] && printf 'int main(void){return 0;}' >"$T/s.c" && "$CCB" -fsanitize=address,undefined "$T/s.c" -o "$T/s.out" 2>/dev/null; then
    ASAN_OPTIONS=$(sh tools/san_opts.sh "$T/s.out"); export ASAN_OPTIONS
    san() {   # san <plugin> <program> [<option for the C>]: builds <program>.san
      bin/hua build "$D/$2.hua" "$T/$2.c" >/dev/null 2>&1 && "$CCB" -std=gnu11 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined -DHUA_LEAK_CHECK $(defines "$1") ${3:-} -Icompiler/runtime -include "$T/$2.c.$1.gen.h" "$T/$2.c" compiler/runtime/hua_rt.c "plugins/$1/native/shim.c" -lm -ldl -o "$T/$2.san" 2>"$T/e" || { bad "sanitizer build of $2: $(head -3 "$T/e")"; return 1; }
    }
    san dns dns_real && { "$T/dns_real.san" "$T/dns_server" >"$T/o" 2>"$T/e" || bad "dns_real under the sanitizers: $(head -8 "$T/e")"; }
    rm -rf "$T/base"; mkdir -p "$T/base/outside" "$T/base/w"; ln -s "$T/base/outside" "$T/base/w/link"
    san watch watch_real && { "$T/watch_real.san" "$T/base" >"$T/o" 2>"$T/e" && cmp -s "$T/o" "$D/watch_real.expected" || bad "watch_real under the sanitizers: $(cat "$T/o"; head -8 "$T/e")"; }
    mkdir "$T/r9"
    san watch watch_random && { "$T/watch_random.san" "$T/r9" 9 20 >"$T/o" 2>"$T/e" || bad "watch_random under the sanitizers: $(head -8 "$T/e")"; }
    # the graphics cards of made-up computers: SYSINFO_ROOT puts a folder before /sys, /proc and /usr
    G="$T/pci"; B="$G/sys/bus/pci/devices"
    card() { mkdir -p "$B/$1"; echo "$2" >"$B/$1/class"; echo "$3" >"$B/$1/vendor"; echo "$4" >"$B/$1/device"; }
    gpus() { r=$("$T/sysinfo_real.san" hua.sh 2>&1 | sed -n '/^gpu/p' | tr '\n' ';'); [ "$r" = "$1" ] || bad "graphics cards: $r, wanted $1"; }
    if san sysinfo sysinfo_real "-DSYSINFO_ROOT=\"$G\""; then
      gpus "gpus=unknown;"
      card 0000:00:1f.0 0x060100 0x8086 0x7a04; gpus "gpus=0;"
      mkdir -p "$G/sys/class/drm/card0"; gpus "gpus=unknown;"
      card 0000:03:00.0 0x030000 0x1002 0x744c; echo 25753026560 >"$B/0000:03:00.0/mem_info_vram_total"
      gpus "gpus=1;gpu=PCI device 1002:744c: 25753026560;"
      mkdir -p "$G/usr/share/misc" "$G/proc/driver/nvidia/gpus/0000:01:00.0"
      printf '# list\n0010  Allied\n\t744c  Wrong\n1002  Advanced Micro Devices, Inc. [AMD/ATI]\n\t744b  Other\n\t744c  Navi 31 [Radeon RX 7900 XT]\n\t\t1002 0e3b  Board\n8086  Intel Corporation\n\ta780  Raptor Lake-S GT1\n' >"$G/usr/share/misc/pci.ids"
      card 0000:00:02.0 0x030000 0x8086 0xa780; card 0000:01:00.0 0x030000 0x10de 0x2786
      printf 'Model: \t\t NVIDIA GeForce RTX 4070\nIRQ:   \t\t 1\n' >"$G/proc/driver/nvidia/gpus/0000:01:00.0/information"
      gpus "gpus=3;gpu=Intel Corporation Raptor Lake-S GT1: unknown;gpu=NVIDIA GeForce RTX 4070: unknown;gpu=Advanced Micro Devices, Inc. [AMD/ATI] Navi 31 [Radeon RX 7900 XT]: 25753026560;"
      card 5582:00:00.0 0x030200 0x1414 0x008e; gpus "gpus=unknown;"
      # a name with characters outside ASCII is kept; a byte that is not UTF-8 (Latin-1) and a control byte become `?`
      rm -rf "$G"; card 0000:01:00.0 0x030000 0x10de 0x2786; mkdir -p "$G/proc/driver/nvidia/gpus/0000:01:00.0"
      N="$G/proc/driver/nvidia/gpus/0000:01:00.0/information"
      printf 'Model: Soci\303\251t\303\251 \342\204\242 \360\237\230\200\n' >"$N"; gpus "$(printf 'gpus=1;gpu=Soci\303\251t\303\251 \342\204\242 \360\237\230\200: unknown;')"
      printf 'Model: a\351b\001c\303\n' >"$N"; gpus "gpus=1;gpu=a?b?c?: unknown;"
      printf 'Model: \300\257\355\240\200\364\220\200\200\n' >"$N"; gpus "gpus=1;gpu=?????????: unknown;"
    fi
    san sysinfo sysinfo_real && { "$T/sysinfo_real.san" hua.sh >"$T/o" 2>"$T/e" && [ ! -s "$T/e" ] || bad "sysinfo_real under the sanitizers: $(head -8 "$T/e")"; }
    if san serial serial_real "-DHP_ABI=2 -pthread"; then
      for part in talk flow events unplug stall open; do serial "$T/serial_real.san" $part; done
    fi
    if san serial serial_real "-DHP_ABI=2 -pthread -Wl,--wrap=ioctl $D/serial_ioctl.c"; then
      serial "$T/serial_real.san" lines
      [ "$(grep '^set ' "$T/e" | tr '\n' ';')" = "set 9600 8N1 - -;set 9600 7E2 - check;set 9600 8O1 - check;set 9600 5M1 - check;set 9600 6S2 - check;" ] || bad "serial, the settings asked of the port: $(cat "$T/e")"
    fi
    # the list of ports of a made-up computer: SERIAL_ROOT puts a folder before /sys
    S="$T/tty"; C="$S/sys/class/tty"; U="$S/sys/devices/usb1/1-2"
    mkdir -p "$U/1-2:1.0/ttyUSB0/tty" "$S/sys/devices/pnp0/00:01" "$S/sys/devices/plat" "$C/ttyUSB0" "$C/ttyS0" "$C/ttyS1" "$C/tty0"
    echo 0403 >"$U/idVendor"; echo 6001 >"$U/idProduct"; echo "FT232R USB UART" >"$U/product"; echo FTDI >"$U/manufacturer"; printf 'A50285BI\n' >"$U/serial"
    ln -s "$U/1-2:1.0/ttyUSB0" "$C/ttyUSB0/device"
    ln -s "$S/sys/devices/pnp0/00:01" "$C/ttyS0/device"; echo 4 >"$C/ttyS0/type"
    ln -s "$S/sys/devices/plat" "$C/ttyS1/device"; echo 0 >"$C/ttyS1/type"
    if san serial serial_real "-DHP_ABI=2 -pthread -DSERIAL_ROOT=\"$S\""; then
      "$T/serial_real.san" list - >"$T/o" 2>"$T/e"
      [ "$(cat "$T/o")" = "/dev/ttyS0||||-1|-1
/dev/ttyUSB0|FT232R USB UART|FTDI|A50285BI|1027|24577" ] && [ ! -s "$T/e" ] || bad "serial, the list of ports: $(cat "$T/o"; head -8 "$T/e")"
    fi
    # the port's own thread, under the thread sanitizer
    if printf 'int main(void){return 0;}' >"$T/s.c" && "$CCB" -fsanitize=thread "$T/s.c" -o "$T/s.out" 2>/dev/null && "$T/s.out" 2>/dev/null; then
      if bin/hua build "$D/serial_real.hua" "$T/tsan.c" >/dev/null 2>&1 && "$CCB" -std=gnu11 -O1 -g -w -fsanitize=thread -DHP_ABI=2 -pthread $(defines serial) -Icompiler/runtime -include "$T/tsan.c.serial.gen.h" "$T/tsan.c" compiler/runtime/hua_rt.c plugins/serial/native/shim.c -lm -ldl -o "$T/serial_real.tsan" 2>"$T/e"; then
        for part in talk events unplug open; do serial "$T/serial_real.tsan" $part; done
      else bad "thread sanitizer build of serial_real: $(head -3 "$T/e")"; fi
    else echo "note os_plugins: the thread sanitizer is not available here; skipped"; fi
  else echo "note os_plugins: sanitizers not available here; skipped"; fi
  HUA_TOOLS="$ROOT/tools"; . "$HUA_TOOLS/toolchain.lib.sh"
  if RZ=$(hua_tc_zig 2>/dev/null); then
    for p in dns watch sysinfo serial; do for tg in x86_64-windows-gnu aarch64-windows-gnu x86_64-linux-musl aarch64-linux-gnu; do
      "$RZ" cc -target $tg -std=gnu11 -O1 -Wall -Werror -c -Icompiler/runtime $(defines $p) $(grep -q '"abi":2' plugins/$p/plugin.json && echo -DHP_ABI=2) -include compiler/runtime/hua_plugin.h plugins/$p/native/shim.c -o "$T/shim.o" >"$T/x.out" 2>&1 || bad "the shim of $p does not compile for $tg: $(head -3 "$T/x.out")"
    done; done
  else echo "note os_plugins: the bundled compiler is not installed (hua toolchain); cross-target compile checks skipped"; fi
fi

for p in dns watch tar sysinfo notify serial; do
  ./hua.sh test plugins/$p/tests/all.hua >"$T/unit" 2>&1 || bad "$p unit tests: $(cat "$T/unit")"
done
# macOS has no Linux symbol names: --check there only holds every symbol to the allow list
for p in dns watch sysinfo serial; do
  sh tools/plugin_audit.sh plugins/$p --check >"$T/audit" 2>&1 || bad "audit $p: $(cat "$T/audit")"
done
[ $fail = 0 ] && echo "os_plugins: ok"
exit $fail
