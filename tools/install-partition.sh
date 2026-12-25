#!/bin/bash
# Cài CongOS vào một phân vùng riêng, cắt từ cuối phân vùng NTFS "DATA", và thêm CongOS vào bảng khởi động (F11), ngay sau hệ đang tự chạy khi bật máy.
#   sudo tools/install-partition.sh --check    chỉ kiểm tra và cho xem kế hoạch, không thay đổi gì
#   sudo tools/install-partition.sh            cài; nếu đã cài thì chỉ cập nhật CongOS, giữ nguyên file bên trong
#   sudo tools/install-partition.sh --remove   gỡ khỏi bảng khởi động (hỏi riêng trước khi xóa phân vùng CongOS)
set -uo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"; esp=/boot/efi; dir=$esp/EFI/congos; keys=/var/lib/congos; label=${CONGOS_FROM:-DATA}; gb=${CONGOS_GB:-20}; need=$((gb * 2097152)); spare=${CONGOS_SPARE:-5}; mode=${1:-}
say() { printf '\n\033[1;34m==>\033[0m %s\n' "$*"; }; die() { printf '\n\033[31mDừng: %s\033[0m\n' "$*" >&2; exit 1; }; must() { "$@" || die "lệnh này thất bại: $*"; }
[ "$(id -u)" = 0 ] || die "cần chạy bằng sudo"; [ -d /sys/firmware/efi ] || die "máy không khởi động bằng UEFI"; findmnt -no FSTYPE $esp | grep -q vfat || die "không thấy phân vùng khởi động tại $esp"
sys() { cat "/sys/class/block/$(basename "$1")/$2"; }; entry() { efibootmgr | sed -n 's/^Boot\([0-9A-F]\{4\}\)\*\? CongOS\b.*/\1/p'; }
espdev=$(findmnt -no SOURCE $esp); disk=/dev/$(lsblk -no PKNAME "$espdev" | head -1); part() { lsblk -rno PATH,PARTLABEL "$disk" | awk '$2=="CongOS"{print $1}'; }
if [ "$mode" = --remove ]; then
  say "Gỡ CongOS"; for b in $(entry); do must efibootmgr -q -b "$b" -B; done; rm -rf "$dir"; echo "   Đã bỏ khỏi bảng khởi động."; p=$(part)
  if [ -n "$p" ]; then echo "   Phân vùng $p còn đó, cùng mọi file trong CongOS."; read -rp "   Xóa luôn phân vùng này? Không lấy lại được. Gõ XOA để xóa: " a; [ "$a" = XOA ] && { must sgdisk -d "$(sys "$p" partition)" "$disk"; partx -d --nr "$(sys "$p" partition 2>/dev/null || echo 0)" "$disk" 2>/dev/null; echo "   Đã xóa. Trong Windows, mở Disk Management rồi Extend Volume để trả chỗ trống cho DATA."; }; fi; exit 0
fi
say "Kiểm tra"
efi="$here/build/congos.efi"; [ -f "$efi" ] || die "chưa có build/congos.efi, hãy chạy ./build.sh trước (không cần sudo)"; grep -aqE '\./etc/(autorun|selftest)' "$efi" && die "build/congos.efi là bản dùng để thử"
for c in ntfsresize ntfs-3g.probe sgdisk partx efibootmgr mokutil sbsign openssl lsblk; do command -v $c > /dev/null || die "thiếu lệnh $c"; done
for f in shimx64.efi mmx64.efi; do [ -f $esp/EFI/ubuntu/$f ] || die "không thấy $esp/EFI/ubuntu/$f"; done; [ "$(sys "$disk" queue/logical_block_size)" = 512 ] || die "ổ này không dùng sector 512 byte, bộ cài chưa hỗ trợ"
room=$(df --output=avail -BM $esp | tail -1 | tr -dc 0-9); [ "$room" -ge 20 ] || die "phân vùng khởi động chỉ còn $room MB"
own=$(part); [ "$(echo "$own" | wc -w)" -le 1 ] || die "có nhiều hơn một phân vùng tên CongOS"
if [ -n "$own" ]; then echo "   Đã có phân vùng CongOS: $own. Chỉ cập nhật CongOS, không đụng tới phân vùng nào."; else
  src=$(lsblk -rno PATH,FSTYPE,LABEL "$disk" | awk -v l="$label" '$2=="ntfs" && $3==l{print $1}'); [ "$(echo "$src" | wc -w)" = 1 ] || die "cần đúng một phân vùng NTFS tên $label trên $disk"
  for a in /sys/class/power_supply/*; do [ "$(cat "$a/type" 2>/dev/null)" = Mains ] && [ "$(cat "$a/online")" = 0 ] && die "hãy cắm sạc trước"; done
  findmnt -S "$src" > /dev/null && die "$label đang được mở trong Mint. Hãy bấm Eject (Unmount) ổ $label rồi chạy lại"
  for p in $(lsblk -rno PATH,FSTYPE "$disk" | awk '$2=="ntfs"{print $1}'); do ntfs-3g.probe --readwrite "$p" > /dev/null 2>&1; r=$?
    if [ $r = 14 ] || { [ "$p" = "$src" ] && [ $r != 0 ]; }; then die "Windows chưa tắt hẳn (Fast Startup), hoặc $p cần kiểm tra lỗi (mã $r). Cắt lúc này có thể mất dữ liệu.
   Hãy vào Windows, mở Command Prompt và gõ:  shutdown /s /t 0
   Nếu vẫn báo lỗi này, chạy trong Windows (quyền Administrator):  powercfg /h off   và   chkdsk của ổ $label, rồi tắt máy lại."; fi; done
  n=$(sys "$src" partition); start=$(sys "$src" start); size=$(sys "$src" size); left=$(( (size - need) / 2048 * 2048 )); cut=$((start + left)); [ $((start % 2048)) = 0 ] && [ $left -gt $need ] || die "phân vùng $label quá nhỏ hoặc không thẳng hàng"
  info=$(ntfsresize --info "$src" 2>&1) || die "ntfsresize không đọc được $label:
$info"
  min=$(echo "$info" | sed -n 's/^You might resize at \([0-9]*\) bytes.*/\1/p'); [ -n "$min" ] || die "không biết $label cần tối thiểu bao nhiêu:
$info"; bytes=$(( left * 512 )); [ $bytes -gt $(( min + spare * 1073741824 )) ] || die "$label chỉ còn trống $(( (size * 512 - min) / 1000000000 )) GB, không đủ để cắt $gb GB và chừa lại $spare GB. Hãy dọn bớt $label."
  echo "   $label là $src: $(( size / 2097152 )) GB, đang chứa khoảng $(( min / 1073741824 )) GB."; say "Chạy thử việc thu nhỏ (chưa ghi gì)"; ntfsresize --no-action --size $bytes "$src" 2>&1 | grep -vE '^ *[0-9.]+ percent' | tail -n 4; [ "${PIPESTATUS[0]}" = 0 ] || die "chạy thử không thành công, chưa có gì thay đổi"
fi
order=$(efibootmgr | sed -n 's/^BootOrder: //p')
usual() { local d=${1%%,*} c; c=$(entry | head -1); [ -n "$c" ] && [ "$d" = "$c" ] && [ -f $keys/bootorder.before ] && d=$(cut -d, -f1 $keys/bootorder.before); echo "$d"; }      # what starts by itself today
place() { echo "$1,$2,$3" | tr ',' '\n' | awk 'NF && !seen[$0]++' | paste -sd,; }                      # the usual one, CongOS, then the others
say "Kế hoạch"
[ -n "$own" ] || { echo "   1. Thu nhỏ $label từ $(( size / 2097152 )) GB còn $(( left / 2097152 )) GB. File bên trong giữ nguyên."; echo "   2. Tạo phân vùng CongOS $(( (size - left) / 2097152 )) GB ở chỗ vừa trống. Windows, Mint và các phân vùng khác không bị đụng tới."; }
echo "   3. Chép CongOS vào $dir và ký cho Secure Boot."; echo "   4. Thêm CongOS vào bảng khởi động F11, ngay sau $(efibootmgr | sed -n "s/^Boot$(usual "$order")\*\? \([^\t]*\).*/\1/p"). Bật máy không bấm F11 thì vẫn vào hệ đó như cũ."
[ "$mode" = --check ] && { echo; echo "Chỉ kiểm tra: chưa thay đổi gì."; exit 0; }
if [ -z "$own" ]; then echo; echo "   Bạn đã sao lưu dữ liệu quan trọng trong $label ra nơi khác chưa? Đừng tắt máy hay rút sạc trong lúc chạy."; read -rp "   Gõ CAT để bắt đầu: " a; [ "$a" = CAT ] || die "bạn chưa đồng ý, chưa có gì thay đổi"; fi
must mkdir -p $keys; must chmod 700 $keys; [ -f $keys/bootorder.before ] || echo "$order" > $keys/bootorder.before
if [ -z "$own" ]; then
  trap '' INT TERM HUP; say "Sao lưu bảng phân vùng"; must sgdisk --backup=$keys/partitions.before "$disk"; sync; echo "   $keys/partitions.before"
  say "Thu nhỏ $label"; echo y | ntfsresize --size $bytes "$src"; [ "${PIPESTATUS[1]}" = 0 ] || die "ntfsresize báo lỗi. Bảng phân vùng chưa đổi. Hãy vào Windows và chạy chkdsk cho ổ $label."
  sync; say "Cập nhật bảng phân vùng"; i=$(sgdisk -i "$n" "$disk"); type=$(echo "$i" | sed -n 's/^Partition GUID code: \([0-9A-F-]*\).*/\1/p'); id=$(echo "$i" | sed -n 's/^Partition unique GUID: //p'); name=$(echo "$i" | sed -n "s/^Partition name: '\(.*\)'/\1/p"); at=$(echo "$i" | sed -n 's/^Attribute flags: //p'); new=1; while [ -e "/sys/class/block/$(basename "$disk")p$new" ] || sgdisk -i $new "$disk" | grep -q 'First sector'; do new=$((new + 1)); done
  [ -n "$type" ] && [ -n "$id" ] || die "không đọc được thông tin phân vùng; bảng phân vùng chưa đổi"
  sgdisk -a 1 -d "$n" -n "$n:$start:$((cut - 1))" -t "$n:$type" -u "$n:$id" -c "$n:$name" -A "$n:=:$at" -a 2048 -n "$new:$cut:$((start + size - 1))" -t "$new:8300" -c "$new:CongOS" "$disk"; sgdisk -v "$disk" | grep -q 'No problems found' || { sgdisk --load-backup=$keys/partitions.before "$disk"; die "bảng phân vùng mới có lỗi nên đã trả lại bảng cũ. $label vẫn dùng được."; }
  partx -u --nr "$n" "$disk"; partx -a --nr "$new" "$disk" 2>/dev/null; udevadm settle 2>/dev/null; sleep 1; own=${disk}p$new
  [ -b "$own" ] && [ "$(sys "$own" start)" = $cut ] && [ "$(sys "$own" size)" = $((size - left)) ] && [ "$(sys "$src" size)" = $left ] || die "Mint chưa nhận bảng phân vùng mới. Hãy khởi động lại Mint rồi chạy lại lệnh này; dữ liệu không sao."
  fresh=1
fi
trap - INT TERM HUP
sig() { dd if="$own" bs=8 count=1 status=none | tr -d '\0'; }
if [ "${fresh:-}" ]; then must dd if=/dev/zero of="$own" bs=1M count=1 conv=fsync status=none; fi      # leftovers of files that once lay here
if [ "$(sig)" != COS1GFS1 ]; then [ -z "$(blkid -p -o value -s TYPE "$own" 2>/dev/null)" ] || die "$own đang chứa dữ liệu của hệ khác"; must "$here/build/root/bin/mkcongfs" "$own"; [ "$(sig)" = COS1GFS1 ] || die "không tạo được ổ của CongOS"; else echo "   Phân vùng CongOS đã có sẵn file, giữ nguyên."; fi
say "Chép và ký CongOS"
if [ ! -f $keys/congos.key ]; then must openssl req -new -x509 -newkey rsa:2048 -nodes -days 3650 -subj "/CN=CongOS local signing key/" -keyout $keys/congos.key -out $keys/congos.pem -addext "extendedKeyUsage=codeSigning" -addext "basicConstraints=critical,CA:FALSE" 2> /dev/null; must openssl x509 -in $keys/congos.pem -outform DER -out $keys/congos.der; fi
must mkdir -p "$dir"; must sbsign --key $keys/congos.key --cert $keys/congos.pem --output "$dir/new.efi" "$efi"; must cp $esp/EFI/ubuntu/shimx64.efi $esp/EFI/ubuntu/mmx64.efi "$dir/"; must mv "$dir/new.efi" "$dir/grubx64.efi"; sync      # shim always starts the file with this name
if [ -z "$(entry)" ]; then say "Thêm vào bảng khởi động"; must efibootmgr -q -c -d "$disk" -p "$(sys "$espdev" partition)" -L CongOS -l '\EFI\congos\shimx64.efi'; fi
b=$(entry | head -1); must efibootmgr -q -o "$(place "$(usual "$order")" "$b" "$order")"; efibootmgr | sed 's/^/   /' | cut -c1-70
if mokutil --sb-state 2>/dev/null | grep -q enabled && ! mokutil --test-key $keys/congos.der 2>/dev/null | grep -q 'already enrolled'; then say "Đăng ký khóa CongOS cho Secure Boot (một lần duy nhất)"; echo "   Đặt một mật khẩu tạm, nhập hai lần. Bạn sẽ cần nó ở lần khởi động tới."; must mokutil --import $keys/congos.der; mok=1; fi
say "Xong"; echo "   Khởi động lại, bấm F11 và chọn CongOS."; [ "${mok:-}" ] && echo "   Lần đầu sẽ có màn hình xanh: chọn Enroll MOK > Continue > Yes > nhập mật khẩu tạm > Reboot, rồi vào lại CongOS."; echo "   Lần tới vào Windows, máy có thể tự kiểm tra ổ $label một lần: hãy để nó chạy xong."; exit 0
