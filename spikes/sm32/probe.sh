#!/bin/sh
# SM32. No output files or temporary files. Do not send unreviewed content.
# Only plain mode opens a file, explicitly selected by the owner.
export LC_ALL=C
exec 2>/dev/null
skip() { printf '%s\n' 'SM32 not supported'; exit 0; }
safe_path() {
    case "$1" in /*) ;; *) return 1 ;; esac
    case "$1" in /|*/../*|*/..|*/./*|*/.|*//*|*/|/proc/*|/sys/*|/dev/*) return 1 ;; esac
    part=$1
    while [ -n "$part" ]; do
        [ ! -L "$part" ] || return 1
        part=${part%/*}
    done
}

# Name matches only. No recursive search through application or system files.
discover() {
    found=0
    usb='/run/kern/card/KERN-DATA/Samples/USB'
    for base in /media/* /mnt/* /data "$usb"/*; do
        safe_path "$base" && [ -d "$base" ] || continue
        case "$base" in
            "$usb"/*) where='KERN-DATA/Samples/USB/<volume>' ;;
            /media/*) where='/media/<volume>' ;;
            /mnt/*) where='/mnt/<volume>' ;;
            *) where='/data' ;;
        esac
        for leaf in Expansions expansions MPC/Expansions Akai/Expansions; do
            safe_path "$base/$leaf" && [ -d "$base/$leaf" ] || continue
            printf 'candidate %s/%s\n' "$where" "$leaf"
            found=1
        done
    done
    [ "$found" = 1 ] || printf '%s\n' 'no conventional folder found'
}

case "$1" in
    ''|discover) discover; exit 0 ;;
    inventory)
        [ "$#" = 2 ] && safe_path "$2" && [ -d "$2" ] || skip
        # The default find traversal ignores symlinks. Emit only counts, even
        # with spaces and embedded line breaks in names. Keep the two walks local.
        for ext in xpm wav; do
            count=$(find "$2" -xdev -maxdepth 6 -type f -iname "*.$ext" -print0 |
                tr -cd '\000' | wc -c)
            case "$ext" in xpm) programs=$((count + 0)) ;; esac
        done
        printf 'SM32 inventory xpm=%d wav=%d\n' "$programs" "$count"
        exit 0 ;;
    plain)
        [ "$#" = 2 ] && safe_path "$2" && [ -f "$2" ] && [ -r "$2" ] || skip
        case "$2" in *.[xX][pP][mM]) ;; *) skip ;; esac
        size=$(stat -c %s "$2") || skip
        [ "$size" -gt 0 ] && [ "$size" -le 1048576 ] || skip ;;
    *) skip ;;
esac

# A restricted XML shape summary, not an importer. Do not resolve entities,
# echo arbitrary tags, text, attributes, filenames, actual values or XML errors.
# Reject unfamiliar syntax before printing anything. Never open a referenced file.
awk '
function reject() { bad=1; exit }
function label(x) { return tolower(x) in known ? x : "?" }
function shape(x) {
    gsub(/^[[:space:]]+|[[:space:]]+$/, "", x)
    if (x == "") return "empty"
    if (x ~ /^[+-]?[0-9]+$/) return "integer"
    if (x ~ /^[+-]?[0-9]*[.][0-9]+([eE][+-]?[0-9]+)?$/) return "decimal"
    if (tolower(x) ~ /[.]wav$/) {
        if (x ~ /^(\/|[A-Za-z]:|\\)/) return "absolute-wav"
        return x ~ /[\/\\]/ ? "relative-wav" : "basename-wav"
    }
    return "text"
}
function report(path, kind, key) {
    key=path " " kind
    if (!(key in counts)) {
        if (total >= 350) reject()
        names[++total]=key
    }
    counts[key]++
}
BEGIN {
    n=split("mpcvobject programname tunecoarse tunefine mpcversion file_version fileversion version program programs type name instrument instruments instrumentnumber pad pads padnumber padnote padnotemap note midinote midi_note notenumber keygroup keygroups keytrack layer layers number index id sample samples samplefile samplefilename samplename samplepath filename filepath file path rootnote tune tuning coarsetune finetune semitone semitones cents pitch level gain volume pan panning velocity velocitystart velocityend velstart velend velocitylow velocityhigh lowvelocity highvelocity minvelocity maxvelocity start end samplestart sampleend keylow keyhigh lowkey highkey active enabled", keys, " ")
    for (i=1;i<=n;i++) known[keys[i]]=1
    RS="<"
}
{
    if (NR==1) { sub(/^\357\273\277/, ""); if ($0 !~ /^[[:space:]]*$/) reject(); next }
    if (NR>120000 || index($0,">")==0) reject()
    tag=substr($0,1,index($0,">")-1)
    if (tolower(tag) ~ /(^|[[:space:]:])(signature|signed|encrypted|license|licence|protected|drm)([[:space:]=\/:]|$)/) reject()
    text=substr($0,index($0,">")+1)
    if (NR==2 && tag ~ /^[?]xml[[:space:]].*[?]$/ && text ~ /^[[:space:]]*$/) next
    # BusyBox awk on Force misparses the slash inside a bracket expression.
    if (substr(tag,1,1)=="/") {
        tag=substr(tag,2); sub(/[[:space:]]+$/,"",tag)
        if (!d || tag!=stack[d]) reject()
        if (!children[d]) report(paths[d],shape(values[d]))
        d--
    } else {
        if (!d && roots++) reject()
        if (++d>24 || !match(tag,/^[a-zA-Z_][a-zA-Z0-9_.:-]*/)) reject()
        name=substr(tag,1,RLENGTH)
        stack[d]=name; paths[d]=paths[d-1] "/" label(name)
        children[d-1]=1; children[d]=0; values[d]=text
        tag=substr(tag,RLENGTH+1)
        while (1) {
            sub(/^[[:space:]]+/,"",tag)
            if (tag=="" || tag=="/") break
            if (!match(tag,/^[a-zA-Z_][a-zA-Z0-9_.:-]*/)) reject()
            attr=substr(tag,1,RLENGTH); tag=substr(tag,RLENGTH+1)
            if (!sub(/^[[:space:]]*=[[:space:]]*/,"",tag)) reject()
            q=substr(tag,1,1); tag=substr(tag,2)
            if ((q!="\"" && q!="\047") || !index(tag,q)) reject()
            report(paths[d] "/@" label(attr),shape(substr(tag,1,index(tag,q)-1)))
            tag=substr(tag,index(tag,q)+1)
        }
        if (tag!="/") next
        report(paths[d],"empty"); d--
    }
    if (text !~ /^[[:space:]]*$/) reject()
}
END {
    if (bad || d || roots!=1 || !total) { print "SM32 not supported"; exit }
    print "SM32 plain schema"
    for (i=1;i<=total;i++) print names[i],counts[names[i]]
}' < "$2" || skip
# Stop before a trailing CRLF appended to the script by PowerShell.
exit 0
