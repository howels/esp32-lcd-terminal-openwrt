# Frame painters for the 30-column Spleen 16x32 status screen.
# Sourced by panel-status and panel-status-demo. The caller sets COLS
# and writes on fd 3. A box glyph is more than one byte, so seg's third
# argument is the column width.

# A row is several coloured fields. COL is the next column.
begin_line() { COL=0; }

# $3 is the column width when $2 is not ASCII. ${#text} counts bytes.
seg() {
	local sgr=$1
	local text=$2
	local cols=$3
	if [ -n "$sgr" ]; then
		printf '\033[%sm%s\033[0m' "$sgr" "$text" >&3
	else
		printf '%s' "$text" >&3
	fi
	if [ -n "$cols" ]; then
		COL=$((COL + cols))
	else
		COL=$((COL + ${#text}))
	fi
}

reps() {
	awk -v c="$1" -v n="$2" 'BEGIN { for (i = 0; i < n; i++) printf "%s", c }'
}

gap_to() {
	local n=$(($1 - COL))
	if [ "$n" -gt 0 ]; then
		printf '%*s' "$n" '' >&3
		COL=$((COL + n))
	fi
}

end_line() {
	printf '\033[K\n' >&3
}
# Glances ok / careful / warning / critical, as bright green / blue /
# magenta / red.
level_colour() {
	if [ "$1" -ge 90 ]; then
		printf '1;91'
	elif [ "$1" -ge 70 ]; then
		printf '95'
	elif [ "$1" -ge 50 ]; then
		printf '94'
	else
		printf '92'
	fi
}

# Used cells are the half-height bar. The remainder is a dim hairline,
# so the two weights are not the same bright stroke.
meter_bar() {
	local colour=$1
	local pct=$2
	local width=$3
	local fill rest
	[ "$width" -lt 1 ] && return 0
	fill=$((pct * width / 100))
	rest=$((width - fill))
	if [ "$fill" -gt 0 ]; then
		seg "$colour" "$(reps "━" "$fill")" "$fill"
	fi
	if [ "$rest" -gt 0 ]; then
		seg 2 "$(reps "─" "$rest")" "$rest"
	fi
}

# Label in white, percent and bar in the threshold colour, optional size
# in cyan at the right edge.
meter_row() {
	local label=$1
	local pct=$2
	local suffix=$3
	local colour pct_s bar_w
	[ "$pct" -lt 0 ] && pct=0
	[ "$pct" -gt 100 ] && pct=100
	colour=$(level_colour "$pct")
	pct_s=$(printf '%3d%%' "$pct")
	begin_line
	seg 2 "│" 1
	seg 37 "$label"
	gap_to 5
	if [ -n "$suffix" ]; then
		[ "${#suffix}" -gt 8 ] && suffix=$(printf '%s' "$suffix" | awk '{ printf "%s", substr($0, length($0) - 7, 8) }')
		bar_w=$((COLS - 6 - 1 - ${#suffix} - 1 - 4))
		[ "$bar_w" -lt 1 ] && bar_w=1
		meter_bar "$colour" "$pct" "$bar_w"
		gap_to $((COLS - 5 - 1 - ${#suffix}))
		seg 36 "$suffix"
	else
		bar_w=$((COLS - 5 - 1 - 4))
		meter_bar "$colour" "$pct" "$bar_w"
	fi
	gap_to $((COLS - 5))
	seg "$colour" "$pct_s"
	seg 2 "│" 1
	end_line
}

header_row() {
	local host=$1
	local ver=$2
	local up=$3
	# ╭─  title  ─…─  uptime  ─╮   (one space before the uptime)
	local room=$((COLS - 2 - 1 - 1 - ${#up} - 2))
	if [ -n "$ver" ] && [ $((${#host} + 1 + ${#ver})) -gt "$room" ]; then
		ver=
	fi
	if [ "${#host}" -gt "$room" ]; then
		host=$(printf '%s' "$host" | awk -v n="$room" '{ printf "%s", substr($0, 1, n) }')
	fi
	begin_line
	seg 2 "╭─" 2
	seg '1;37' "$host"
	if [ -n "$ver" ]; then
		seg 36 " $ver"
	fi
	room=$((COLS - COL - 1 - ${#up} - 2))
	[ "$room" -lt 1 ] && room=1
	seg 2 "$(reps "─" "$room")" "$room"
	seg '' " "
	seg '1;36' "$up"
	seg 2 "─╮" 2
	end_line
}

rule_row() {
	begin_line
	seg 2 "├" 1
	seg 2 "$(reps "─" $((COLS - 2)))" $((COLS - 2))
	seg 2 "┤" 1
	end_line
}

empty_row() {
	begin_line
	seg 2 "│" 1
	gap_to $((COLS - 1))
	seg 2 "│" 1
	end_line
}

load_colour() {
	local l1=$1
	local ncpu=$2
	if [ "$l1" -ge $((500 * ncpu)) ]; then
		printf '1;91'
	elif [ "$l1" -ge $((100 * ncpu)) ]; then
		printf '95'
	elif [ "$l1" -ge $((70 * ncpu)) ]; then
		printf '94'
	else
		printf '92'
	fi
}

# $1 $2 $3 are the 1, 5 and 15 minute averages. $4 $5 $6 are their colours.
load_row() {
	begin_line
	seg 2 "│" 1
	gap_to 2
	seg 2 "1m"
	seg "$4" " $1"
	gap_to 11
	seg 2 "5m"
	seg "$5" " $2"
	gap_to 20
	seg 2 "15m"
	seg "$6" " $3"
	gap_to $((COLS - 1))
	seg 2 "│" 1
	end_line
}

# $1 name colour, $2 name, $3 value colour, $4 value, $5 proto.
iface_row() {
	local name=$2
	local value=$4
	local proto=$5
	local room
	[ "${#name}" -gt 5 ] && name=$(printf '%s' "$name" | awk '{ printf "%s", substr($0, 1, 5) }')
	room=$((COLS - 6))
	if [ -n "$proto" ]; then
		room=$((room - 1 - ${#proto}))
	fi
	[ "$room" -lt 1 ] && room=1
	if [ "${#value}" -gt "$room" ]; then
		value=$(printf '%s' "$value" | awk -v n="$room" '{ printf "%s", substr($0, 1, n) }')
	fi
	begin_line
	seg 2 "│" 1
	seg "$1" "$name"
	gap_to 6
	seg "$3" "$value"
	if [ -n "$proto" ]; then
		gap_to $((COLS - 1 - ${#proto}))
		seg 2 "$proto"
	fi
	gap_to $((COLS - 1))
	seg 2 "│" 1
	end_line
}

kv_row() {
	begin_line
	seg 2 "│" 1
	seg "$1" "$2"
	gap_to 6
	seg "$3" "$4"
	gap_to $((COLS - 1))
	seg 2 "│" 1
	end_line
}

# Bottom rule. $3 is the conntrack count/limit, for example 128/16k.
footer_row() {
	local rx=$1
	local tx=$2
	local conn=$3
	local mark
	begin_line
	seg 2 "╰" 1
	seg 36 "rx"
	seg '1;36' " $rx"
	seg 33 " tx"
	seg '1;33' " $tx"
	if [ -n "$conn" ]; then
		mark=" con $conn"
		if [ $((COL + ${#mark} + 1)) -le "$COLS" ]; then
			gap_to $((COLS - 1 - ${#mark}))
			seg 37 " con"
			seg 36 " $conn"
		fi
	fi
	gap_to $((COLS - 1))
	seg 2 "╯" 1
	end_line
}
