#!/bin/bash
# Cài CongOS bên cạnh hệ Linux đang có. Không chia lại ổ, không sửa phân vùng nào.
#   sudo tools/install-laptop.sh            cài hoặc cập nhật
#   sudo tools/install-laptop.sh --remove   gỡ sạch
#   tools/install-laptop.sh --dry-run       chỉ xem sẽ làm gì, không thay đổi
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"; img=/congos/congos.img; esp=/boot/efi; dir=$esp/EFI/congos; keys=/var/lib/congos; menu=/etc/grub.d/42_congos; cfg=/etc/default/grub.d/90_congos.cfg; dry=; [ "${1:-}" = --dry-run ] && dry=1
say() { printf '\n\033[1;34m==>\033[0m %s\n' "$*"; }; die() { printf '\033[31mDừng: %s\033[0m\n' "$*" >&2; exit 1; }; run() { if [ "$dry" ]; then printf '   [sẽ chạy] %s\n' "$*"; else "$@"; fi; }; ask() { [ "$dry" ] && return 0; read -rp "$1 [y/N] " a; [[ $a == [yY]* ]]; }
[ "$dry" ] || [ "$(id -u)" = 0 ] || die "cần chạy bằng sudo"
if [ "${1:-}" = --remove ]; then
  say "Gỡ CongOS"; [ -f $img ] && { ask "Xóa $img cùng MỌI FILE trong CongOS?" && rm -f $img && rmdir --ignore-fail-on-non-empty /congos || echo "   giữ lại $img"; }
  rm -f $menu $cfg; rm -rf $dir; update-grub; [ -f $keys/bootorder.before ] && efibootmgr -q -o "$(cat $keys/bootorder.before)" && rm -f $keys/bootorder.before || true; echo; echo "Đã gỡ. Khóa ký vẫn ở $keys; muốn bỏ khỏi Secure Boot: sudo mokutil --delete $keys/congos.der"; exit 0
fi
say "Kiểm tra máy"
[ -d /sys/firmware/efi ] || die "máy không khởi động bằng UEFI"; [ -f "$here/build/congos.efi" ] || die "chưa có build/congos.efi, hãy chạy ./build.sh trước (không cần sudo)"
if grep -aqE '\./etc/(autorun|selftest)' "$here/build/congos.efi"; then die "build/congos.efi là bản dùng để thử"; fi
for c in sbsign mokutil openssl update-grub dumpe2fs; do command -v $c >/dev/null || PATH=$PATH:/sbin:/usr/sbin command -v $c >/dev/null || die "thiếu lệnh $c"; done
dev=$(findmnt -no SOURCE /); [ "$(findmnt -no FSTYPE /)" = ext4 ] || die "phân vùng / không phải ext4"; [[ $dev == /dev/nvme* ]] || die "phân vùng / không nằm trực tiếp trên ổ NVMe ($dev)"
free=$(( $(df --output=avail -B1M / | tail -1) )); echo "   / là $dev, còn trống $free MB"
if [ -f $img ]; then echo "   $img đã có, giữ nguyên dữ liệu bên trong"; else
  size=$(( free - 5120 )); [ $size -gt 8192 ] && size=8192; size=$(( size / 256 * 256 )); [ $size -ge 2048 ] || die "cần trống ít nhất khoảng 7 GB (để lại 5 GB cho Linux)"
  say "Tạo ổ cho CongOS: $size MB tại $img"; ask "Đồng ý tạo?" || die "bạn đã chọn không"
  run mkdir -p /congos; run dd if=/dev/zero of=$img.new bs=4M count=$(( size / 4 )) conv=fsync status=progress; run "$here/build/root/bin/mkcongfs" $img.new; run sync
  if [ ! "$dry" ] && filefrag -v $img.new | grep -q unwritten; then rm -f $img.new; die "Linux chưa ghi thật toàn bộ file, hãy chạy lại"; fi   # CongOS writes straight to these blocks
  run chmod 600 $img.new; run mv $img.new $img; run sync
fi
say "Ký kernel cho Secure Boot"
if [ ! -f $keys/congos.key ]; then run mkdir -p $keys; run chmod 700 $keys; run openssl req -new -x509 -newkey rsa:2048 -nodes -days 3650 -subj "/CN=CongOS local signing key/" -keyout $keys/congos.key -out $keys/congos.pem -addext "extendedKeyUsage=codeSigning" -addext "basicConstraints=critical,CA:FALSE"; run openssl x509 -in $keys/congos.pem -outform DER -out $keys/congos.der; fi
run mkdir -p $dir; [ -f $dir/congos.efi ] && run cp $dir/congos.efi $dir/congos-previous.efi
run sbsign --key $keys/congos.key --cert $keys/congos.pem --output $dir/congos.efi "$here/build/congos.efi"
say "Thêm CongOS vào menu khởi động (GRUB)"
write() { if [ "$dry" ]; then echo "   [sẽ ghi] $1:"; sed 's/^/      /'; else cat > "$1"; fi; }
write $menu <<'G'
#!/bin/sh
exec tail -n +3 $0
menuentry 'CongOS' --class congos { insmod part_gpt; insmod fat; insmod chain; search --no-floppy --file --set=root /EFI/congos/congos.efi; chainloader /EFI/congos/congos.efi; }
menuentry 'CongOS (previous version)' --class congos { insmod part_gpt; insmod fat; insmod chain; search --no-floppy --file --set=root /EFI/congos/congos.efi; chainloader /EFI/congos/congos-previous.efi; }
G
[ "$dry" ] || chmod 755 $menu
write $cfg <<'G'
# Written by the CongOS installer: always show the menu, with Windows in it.
GRUB_TIMEOUT_STYLE=menu
GRUB_TIMEOUT=8
GRUB_DISABLE_OS_PROBER=false
G
run update-grub
if mokutil --sb-state 2>/dev/null | grep -q enabled && ! mokutil --test-key $keys/congos.der 2>/dev/null | grep -q 'already enrolled'; then
  say "Secure Boot đang bật: cần đăng ký khóa CongOS một lần"
  echo "   Đặt một mật khẩu tạm (nhập hai lần). Lần khởi động tới sẽ có màn hình xanh MOK management:"; echo "   chọn Enroll MOK > Continue > Yes > nhập mật khẩu đó > Reboot."; run mokutil --import $keys/congos.der
fi
cur=$(efibootmgr | sed -n 's/^BootOrder: //p'); lin=$(efibootmgr | sed -n 's/^Boot\([0-9A-F]*\)\*\? ubuntu.*/\1/p' | head -1)
if [ -n "$lin" ] && [ "${cur%%,*}" != "$lin" ]; then say "Máy đang tự vào mục khác trước GRUB (thứ tự: $cur)"; echo "   Để hiện menu 3 hệ điều hành mỗi lần bật máy, GRUB phải đứng đầu. Windows vẫn có trong menu đó."; new="$lin,$(echo "$cur" | tr ',' '\n' | grep -v "^$lin$" | paste -sd,)"; [ "$dry" ] || { mkdir -p $keys; echo "$cur" > $keys/bootorder.before; }; if ask "Đổi thứ tự thành $new?"; then run efibootmgr -q -o "$new"; echo "   (thứ tự cũ được ghi ở $keys/bootorder.before)"; fi; fi
say "Xong"; echo "   Nên TẮT HẲN hoặc khởi động lại Mint bình thường (không ngủ đông) trước khi vào CongOS."
