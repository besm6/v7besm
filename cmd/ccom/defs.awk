# defs.h cut down to what one unit reaches, for the one-pass ccom: unit.sh -1.
#
#   awk -f defs.awk -v unit=x.p2c -v defs=defs.h <declaration-lines
#
# A declaration of defs.h is kept when a name it declares is a word of the
# unit, of the header lines it gets (stdin), or of a declaration already kept;
# a const list keeps only the constants so reached.  Every name declared costs
# the compiler arena.  Comments are dropped with what they precede.
function words(s, set,    n, i, w) {
    n = split(s, w, /[^A-Za-z0-9_$]+/)
    for (i = 1; i <= n; i++)
        if (w[i] ~ /^[A-Za-z_$]/)
            set[w[i]] = 1
}
# The item's text without comments, for scanning; kept items print their own.
function strip(s,    out, i, c, n, st) {
    out = ""; n = length(s); st = 0
    for (i = 1; i <= n; i++) {
        c = substr(s, i, 1)
        if (st == 1) { if (c == "\n") { st = 0; out = out c }; continue }
        if (st == 2) { if (c == "*" && substr(s, i + 1, 1) == "/") { st = 0; i++ }; continue }
        if (st == 3) { out = out c; if (c == "\\") { out = out substr(s, ++i, 1) } else if (c == q) st = 0; continue }
        if (c == "/" && substr(s, i + 1, 1) == "/") { st = 1; continue }
        if (c == "/" && substr(s, i + 1, 1) == "*") { st = 2; i++; continue }
        if (c == "'" || c == "\"") { st = 3; q = c }
        out = out c
    }
    return out
}
# Splits s at commas outside brackets into part[1..n]; returns n.
function commas(s, part,    n, i, c, d, b) {
    n = 0; d = 0; b = 1
    for (i = 1; i <= length(s); i++) {
        c = substr(s, i, 1)
        if (c ~ /[([{]/) d++
        else if (c ~ /[)\]}]/) d--
        else if (c == "," && d == 0) { part[++n] = substr(s, b, i - b); b = i + 1 }
    }
    part[++n] = substr(s, b)
    return n
}
BEGIN {
    while ((getline line <unit) > 0)
        words(line, used)
    # Cut defs.h into items, each ending at a ';' outside braces and comments.
    nit = 0; cur = ""; st = 0; d = 0
    while ((getline line <defs) > 0) {
        line = line "\n"
        for (i = 1; i <= length(line); i++) {
            c = substr(line, i, 1); cur = cur c
            if (st == 1) { if (c == "\n") st = 0; continue }
            if (st == 2) { if (c == "*" && substr(line, i + 1, 1) == "/") { st = 0; cur = cur "/"; i++ }; continue }
            if (st == 3) { if (c == "\\") { cur = cur substr(line, ++i, 1) } else if (c == q) st = 0; continue }
            if (c == "/" && substr(line, i + 1, 1) == "/") st = 1
            else if (c == "/" && substr(line, i + 1, 1) == "*") { st = 2; cur = cur "*"; i++ }
            else if (c == "'" || c == "\"") { st = 3; q = c }
            else if (c == "{") d++
            else if (c == "}") d--
            else if (c == ";" && d == 0) { item[++nit] = cur; cur = "" }
        }
    }
    tail = cur
}
{ words($0, used) }
END {
    # Name an item's declarations: nm[k, j] for j = 1..nn[k]; a const item
    # has an entry per constant, entry text ent[k, j], prefix pre[k].
    for (k = 1; k <= nit; k++) {
        s = strip(item[k])
        sub(/^[ \t\n]*/, "", s); sub(/;[ \t\n]*$/, "", s)
        body[k] = s
        if (s ~ /^const[ \t\n]/) {
            kind[k] = "c"
            n = commas(s, part)
            for (j = 1; j <= n; j++) {
                e = part[j]; sub(/^[ \t\n]*/, "", e)
                lhs = e; sub(/=.*/, "", lhs)
                name = lhs; sub(/[^A-Za-z0-9_$]*$/, "", name); sub(/.*[^A-Za-z0-9_$]/, "", name)
                if (j == 1) {       # "const int " stays in front of whichever comes first
                    p = match(lhs, name "[^A-Za-z0-9_$]*$")
                    pre[k] = substr(e, 1, p - 1); e = substr(e, p)
                }
                sub(/[ \t\n]*$/, "", e)
                nm[k, j] = name; ent[k, j] = e
            }
            nn[k] = n
        } else if (s ~ /^typedef[ \t\n]/) {
            kind[k] = "t"
            t = s; while (gsub(/\{[^{}]*\}/, " ", t)) ;     # depth 0 only
            name = t; sub(/(\[[^]]*\][ \t\n]*)+$/, "", name)
            sub(/[^A-Za-z0-9_$]*$/, "", name); sub(/.*[^A-Za-z0-9_$]/, "", name)
            nm[k, 1] = name; nn[k] = 1
            if (s ~ /^typedef[ \t\n]+enum[ \t\n]*\{/) {     # and its members
                m = s; sub(/^[^{]*\{/, "", m); sub(/\}.*/, "", m)
                n = commas(m, part)
                for (j = 1; j <= n; j++) {
                    e = part[j]; gsub(/[^A-Za-z0-9_$]/, "", e)
                    if (e != "") nm[k, ++nn[k]] = e
                }
            }
        } else if (s ~ /^[A-Za-z_][A-Za-z0-9_ \t*]*\(/) {
            kind[k] = "p"
            name = s; sub(/\(.*/, "", name); sub(/.*[^A-Za-z0-9_$]/, "", name)
            nm[k, 1] = name; nn[k] = 1
        } else {
            kind[k] = "x"; keep[k] = 1; words(s, used)
        }
    }
    do {
        more = 0
        for (k = 1; k <= nit; k++) {
            if (kind[k] == "c") {
                for (j = 1; j <= nn[k]; j++)
                    if (!((k, j) in kc) && (nm[k, j] in used)) {
                        kc[k, j] = 1; keep[k] = 1; more = 1; words(ent[k, j], used)
                    }
            } else if (!(k in keep)) {
                for (j = 1; j <= nn[k]; j++)
                    if (nm[k, j] in used) { keep[k] = 1; more = 1; words(body[k], used); break }
            }
        }
    } while (more)
    for (k = 1; k <= nit; k++) {
        if (!(k in keep)) continue
        if (kind[k] != "c") { printf "%s", item[k]; continue }
        out = ""
        for (j = 1; j <= nn[k]; j++)
            if ((k, j) in kc) out = out (out == "" ? "" : ",\n      ") ent[k, j]
        printf "\n%s%s;", pre[k], out
    }
    printf "%s", tail
}
