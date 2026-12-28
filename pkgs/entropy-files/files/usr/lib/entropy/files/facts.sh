#!/bin/sh
# What the About window shows, one "key<TAB>value" line each. Read once per opening.
export LC_ALL=C
say() { [ -n "$2" ] && printf '%s\t%s\n' "$1" "$2"; }
[ -r /usr/share/entropy/entropy.conf ] && . /usr/share/entropy/entropy.conf
say version "$OS_VERSION${OS_CODENAME:+, $OS_CODENAME}"
say author "$OS_AUTHOR"
say tagline "$OS_TAGLINE"
say kernel "$(cat /proc/sys/kernel/osrelease)"
say desktop "Hyprland $(hyprctl version -j 2>/dev/null | jq -r .version)"

# Firmware often leaves these as a form nobody filled in.
dmi() { sed -E '/^(To [Bb]e [Ff]illed.*|System (Product Name|manufacturer|Version)|Default string|OEM|None|Not Applicable|INVALID)$/d' "/sys/class/dmi/id/$1" 2>/dev/null; }
vendor=$(dmi sys_vendor) product=$(dmi product_name)
case $vendor in LENOVO) product=$(dmi product_version); vendor=Lenovo ;; esac
[ -n "$product" ] || product=$(dmi board_name) vendor=$(dmi board_vendor)
case $product in "$vendor"*) vendor= ;; esac
say computer "$(echo $vendor $product | sed -E 's/ (Inc\.|Co\., Ltd\.|COMPUTER INC\.)//; s/Micro-Star International/MSI/')"

cpu=$(sed -n 's/^model name[^:]*: //p' /proc/cpuinfo | head -n 1 | sed -E 's/\((R|TM|tm)\)//g; s/ CPU//; s/ @.*//; s/ [0-9]+-Core Processor//; s/ (with|w\/) .*Graphics//; s/  +/ /g')
say processor "$cpu ($(nproc))"

lspci 2>/dev/null | sed -nE 's/^[^ ]+ (VGA compatible|3D|Display) controller: //p' | while IFS= read -r g; do
  g=$(echo "$g" | sed -E 's/ \(rev [0-9a-f]+\)//; s/Corporation //; s/Advanced Micro Devices, Inc\. \[AMD\/ATI\]/AMD/; s/^Red Hat, Inc\. //')
  # "NVIDIA GA102 [GeForce RTX 3090]": the name people know is in the last brackets.
  case $g in *\[*\]) g="${g%% *} $(echo "$g" | sed -E 's/.*\[([^]]*)\]$/\1/')" ;; esac
  say graphics "$g"
done

awk '/^MemTotal:/{t=$2} /^MemAvailable:/{a=$2} END{printf "memory\t%.0f %.0f\n", (t-a)*1024, t*1024}' /proc/meminfo
say disk "$(df -B1 --output=used,size / | awk 'NR==2{print $1, $2}')"
say up "$(( $(date +%s) - $(cut -d. -f1 /proc/uptime) ))"
# The installer writes the machine's number once, at install time.
say installed "$(stat -c %Y /etc/machine-id 2>/dev/null)"
