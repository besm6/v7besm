#!/bin/sh
# The whole thing on the machine: boot Unix under SIMH, compile, assemble, link
# and run a program there, then compile the compiler with its two passes and
# compare the text with what b6ccom writes.  By hand: not a ctest.
#
#   simh.sh [unit ...]          units to compile; all eleven by default
#
# Uses the disks of a finished `make', copied, and a scratch pack for md2.
root=$(cd "$(dirname "$0")/../../.." && pwd)
units=${*:-workmain out lex types expr gen parse stmt cgstmt decl work}
k=$root/build/kernel b=$root/build/cmd
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
sh "$root/cmd/ccom/native.sh" "$root/build" "$tmp" || exit 1
cd "$tmp" || exit 1
cat >hello.p2c <<'EOF'
int printf(char *, ...);
int fib(int n) { return n < 2 ? n : fib(n-1) + fib(n-2); }
void main(int argc, char **argv) {
    char *p;
    for (p = argv[0]; *p; p++) ;
    printf("%s: %d letters, fib(15) = %d, pi = %.4f\n", argv[0], p - argv[0], fib(15), 3.14159);
}
EOF
# An error, whose text ccom1 reads from /usr/lib/ccom.err.
echo 'void main(int argc, char **argv) { undef = 1; }' >bad.p2c
cat >run <<EOF
PATH=/bin:/usr/bin:.; export PATH
cd /mnt
cc -o hello hello.p2c && ./hello
ccom1 bad.p2c t.ir | grep Error
for i in $units; do
    if ccom1 \$i.p2c t.ir && ccom2 t.ir t.s; then
        if cmp t.s \$i.s; then echo same \$i; else echo DIFFERS \$i; fi
    else echo FAILED \$i; fi
done
echo all'DONE'
EOF
{
    echo default; echo owner 0; echo group 0; echo dirmode 0755; echo filemode 0644
    echo dir /lost+found
    for f in hello.p2c bad.p2c run $(for u in $units; do echo $u.p2c $u.s; done); do
        printf 'file /%s\nsource %s\nmode 0644\n' $f $f
    done
} >manifest
"$b/fsutil/b6fsutil" -n -M manifest work.img >/dev/null || exit 1
"$b/fsutil/b6fsutil" -S work.img work3102.disk || exit 1
"$b/fsutil/b6fsutil" -S "$k/test/root.img" root3103.disk || exit 1
"$b/fsutil/b6fsutil" -S "$k/test/usr.img" usr3104.disk || exit 1
cat >sim.ini <<EOF
reset
set cpu latin
set mmu cache
set tty25 raw8
attach tty25 console
attach md00 root3103.disk
attach -r md01 usr3104.disk
attach md02 work3102.disk
attach -n drum0 a0.drum
attach -n drum1 a1.drum
load $k/unix
expect "# " send after=20000 delay=20000 "/etc/mount /dev/md1 /usr -r; /etc/mount /dev/md2 /mnt; sh /mnt/run\r"; step 2000000000
expect "allDONE" echof "finished"; quit
step 2000000000
step 2000000000
step 2000000000
echof "TIMEOUT"
exit 1
EOF
time besm6 sim.ini </dev/null 2>&1 | tr -d '\r' | tail -40
