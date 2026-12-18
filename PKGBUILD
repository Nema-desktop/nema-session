# Maintainer: Nema Desktop <https://github.com/nema-desktop>
pkgname=nema-session
pkgver=0.3.0
pkgrel=1
pkgdesc='Generic, standalone Linux session manager (logout, power, lock) for any desktop or window manager'
arch=('x86_64' 'aarch64')
url='https://github.com/nema-desktop/nema-session'
license=('MIT')
depends=('glib2')
makedepends=('git' 'gettext' 'pkgconf')
checkdepends=('dbus')
optdepends=('wmctrl: graceful window closing on X11 sessions'
            'swayidle: idle screen lock on Wayland'
            'libnotify: warnings before a scheduled shutdown (notify-send)'
            'xprintidle: idle screen lock on X11'
            'polkit: authorization prompts for power actions'
            'elogind: session and power backend on systems without systemd'
            'consolekit2: alternative session backend')
backup=('etc/nema-session/nema-session.conf')
# Built straight from the main branch on GitHub: no release tag needed.
source=("git+$url.git")
sha256sums=('SKIP')

pkgver() {
  cd "$pkgname"
  printf '%s.r%s.%s' \
    "$(sed -n 's/^#define NEMA_VERSION "\(.*\)"/\1/p' include/nema.h)" \
    "$(git rev-list --count HEAD)" "$(git rev-parse --short HEAD)"
}

build() {
  cd "$pkgname"
  make PREFIX=/usr SYSCONFDIR=/etc
}

check() {
  cd "$pkgname"
  make PREFIX=/usr SYSCONFDIR=/etc check
}

package() {
  cd "$pkgname"
  make PREFIX=/usr SYSCONFDIR=/etc DESTDIR="$pkgdir" install
  install -Dm644 LICENSE -t "$pkgdir/usr/share/licenses/$pkgname/"
  install -Dm644 README.md -t "$pkgdir/usr/share/doc/$pkgname/"
}
