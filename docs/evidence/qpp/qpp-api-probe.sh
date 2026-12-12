#!/bin/sh
# Real-QPP API probe on the QNX 8.0 guest. Each line shows the command and what QPP answered.
Q=${QPP:-/tmp/qpp}; M=/dev/qpp-probe
$Q -m $M -l ERR & sleep 2
run() { echo "\$ $*"; eval "$@" 2>&1; echo "  -> exit $?"; }
$Q --version
run "ls -d $M"
run "mkdir $M/a"
run "mkdir $M/a/b"
run "echo 21.5 > '$M/a/b/temp?datatype=double,text'"
run "cat '$M/a/b/temp?text'"
run "cat '$M/a/b/temp?metadata=datatype'"
run "echo abc > '$M/a/b/temp?datatype=double,text'"
run "echo 1 > '$M/a/b/temp?datatype=string,text'"
run "echo true > '$M/a/b/flag?datatype=boolean,text'"
run "cat '$M/a/b/flag?text'"
run "echo true > '$M/a/b/flag2?datatype=bool,text'"
run "echo hello > '$M/a/b/name?datatype=string,text'"
run "cat '$M/a/b/name?text'"
run "echo 1 > '$M/a/b/x.y?datatype=double,text'"
run "mkdir $M/a/c.d"
run "rmdir $M/a/b"
run "rm $M/a/b/temp"
run "ls -a $M/a/b"
run "rm $M/a/b/flag $M/a/b/name"
run "rm $M/a/b"
run "rmdir $M/a/b"
run "rmdir $M/a"
run "ls -a $M"
slay qpp
