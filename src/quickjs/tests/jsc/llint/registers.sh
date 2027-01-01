#!/bin/sh
set -eu
bad=0
for object in "$@"; do
  llvm-objdump -d --no-show-raw-insn "$object" | awk -v file="$(basename "$object")" '
    function split_ops(s, out,    n, i, ch, depth, cur) {
      n = 0
      depth = 0
      cur = ""
      for (i = 1; i <= length(s); i++) {
        ch = substr(s, i, 1)
        if (ch == "(" || ch == "[") depth++
        else if (ch == ")" || ch == "]") depth--
        if (ch == "," && depth == 0) {
          gsub(/^[ \t]+|[ \t]+$/, "", cur)
          out[++n] = cur
          cur = ""
        } else {
          cur = cur ch
        }
      }
      gsub(/^[ \t]+|[ \t]+$/, "", cur)
      if (cur != "") out[++n] = cur
      return n
    }
    /file format/ { arm = /aarch64|arm64/ }
    /^[0-9a-f]+ <.*>:$/ { body = $2; if (body ~ /llint_(op|after|step|catch)_/) bodies++; next }
    body !~ /llint_/ || body ~ /initialization/ { next }
    !/^[ \t]*[0-9a-f]+:[ \t]*\t/ { next }
    {
      pos = index($0, "\t")
      insn = substr($0, pos + 1)
      if (arm) sub(/[ \t]*\/\/.*$/, "", insn)
      else sub(/[ \t]*#.*$/, "", insn)
      sub(/[ \t]+$/, "", insn)
      while (!arm && insn ~ /^(lock|rep[enz]*|data16)[ \t]+/) sub(/^(lock|rep[enz]*|data16)[ \t]+/, "", insn)
      op = insn
      ops = ""
      if (match(insn, /[ \t]+/)) {
        op = substr(insn, 1, RSTART - 1)
        ops = substr(insn, RSTART + RLENGTH)
      }
      if ((!arm && op ~ /^call/) || (arm && op ~ /^blr?$/)) {
        print file ": calls: " body " " $0
        bad = 1
      }
      n = split_ops(ops, arg)
      writes = 0
      if (!arm) {
        xreg = "^%r1[2-5][dwb]?$"
        if (n == 1) {
          if (arg[1] ~ xreg && op !~ /^(push|mul|imul|div|idiv|jmp|call)[a-z]*$/) writes = 1
        } else if (n >= 2) {
          if (arg[n] ~ xreg && op !~ /^(cmp|test|u?comis|v?p?test)[a-z0-9]*$/ && op !~ /^bt[wlq]?$/) writes = 1
          if (op ~ /^(xchg|xadd)[a-z]*$/ && arg[1] ~ xreg) writes = 1
        }
      } else {
        areg = "^[wx]2[5-8]$"
        if (ops ~ /\[x2[5-8](,[^]]*)?\]!|\[x2[5-8]\],/) {
          writes = 1
        } else if (op ~ /^(ldp|ldnp|ldpsw|ldxp|ldaxp|casp)[a-z]*$/) {
          if ((n >= 1 && arg[1] ~ areg) || (n >= 2 && arg[2] ~ areg)) writes = 1
        } else if (op ~ /^(ldadd|ldclr|ldeor|ldset|ldsmax|ldsmin|ldumax|ldumin|swp)[a-z]*$/) {
          if (n >= 2 && arg[2] ~ areg) writes = 1
        } else if (op ~ /^(stxr|stlxr|stxp|stlxp)[a-z]*$/) {
          if (n >= 1 && arg[1] ~ areg) writes = 1
        } else if (!(op ~ /^(st|cmp|cmn|tst|ccmp|ccmn|fcmp|fccmp|cbz|cbnz|tbz|tbnz|br|bl|blr|ret|prfm|prfum|dc|ic|at|tlbi|msr|sys|hint|nop|dmb|dsb|isb)/ || op == "b" || op ~ /^b\./) && n >= 1 && arg[1] ~ areg) {
          writes = 1
        }
      }
      if (writes) {
        print file ": writes: " body " " $0
        bad = 1
      }
      if (((!arm && op ~ /^push/) || (arm && ops ~ /\[sp, #-/)) && body != last) {
        print file ": saves registers: " body
        last = body
      }
    }
    END { if (!bodies) { print file ": no body"; bad = 1 } exit bad }' || bad=1
done
[ "$bad" = 0 ] && echo "registers: good"
exit "$bad"
