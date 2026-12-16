# Helwan Linux Distro Product
# Maintainer        : Saeed Badreldin (sma Coding Channel)
# Project Name      : Nema Desktop
# Project Repsitory : https://github.com/nema-desktop
# Distro Repsitory  : https://github.com/helwan-linux
# Website           : https://helwan-linux.github.io/helwanlinux/
# E-mail            : helwanlinux@gmail.com

pkgname=nema-session
pkgver=0.2.0
pkgrel=1
pkgdesc='Generic, standalone Linux session manager (logout, power, lock) for any desktop or window manager'
arch=('x86_64' 'aarch64')
url='https://github.com/nema-desktop/nema-session'
license=('MIT')
depends=('glib2')
makedepends=('gettext' 'pkgconf')
checkdepends=('dbus')
optdepends=('wmctrl: graceful window closing on X11 sessions'
            'swayidle: idle screen lock on Wayland'
            'xprintidle: idle screen lock on X11'
            'polkit: authorization prompts for power actions'
            'elogind: session and power backend on systems without systemd'
            'consolekit2: alternative session backend')
backup=('etc/nema-session/nema-session.conf')
source=("$pkgname-$pkgver.tar.gz::$url/archive/refs/tags/v$pkgver.tar.gz")
# Run `updpkgsums` once the v$pkgver tag exists on GitHub.
sha256sums=('SKIP')

build() {
  cd "$pkgname-$pkgver"
  make PREFIX=/usr SYSCONFDIR=/etc
}

check() {
  cd "$pkgname-$pkgver"
  make PREFIX=/usr SYSCONFDIR=/etc check
}

package() {
  cd "$pkgname-$pkgver"
  make PREFIX=/usr SYSCONFDIR=/etc DESTDIR="$pkgdir" install
  install -Dm644 LICENSE -t "$pkgdir/usr/share/licenses/$pkgname/"
  install -Dm644 README.md -t "$pkgdir/usr/share/doc/$pkgname/"
}
