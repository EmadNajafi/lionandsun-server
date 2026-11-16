# Lion and Sun server

A light voice-chat server for gamers (voice, channels, text chat, screen sharing). Runs on the smallest VPS: a few MB of RAM.

## Install (one command)

On a 64-bit Linux VPS with systemd (Ubuntu, Debian, ...), as root:

```bash
curl -fsSL https://github.com/EmadNajafi/lionandsun-server/releases/latest/download/install.sh | sudo sh
```

At the end it shows your **server address** and a one-time **OWNER CODE**. In the Lion and Sun app press **"I set up a new server"**, enter the address, the owner code, and the username and password you want: that account becomes the owner.

Your friends download the app ([LionAndSunSetup.exe](https://github.com/EmadNajafi/lionandsun-server/releases/latest/download/LionAndSunSetup.exe)), press **"+ Join a server"** and enter the address.

**Open port 7700 for both UDP and TCP** in your hosting provider's firewall panel, if it has one.

Run the same command again to update; accounts, channels and the certificate are kept.

Options: `LIONSUN_PORT=7701`, `LIONSUN_NAME="My Server"`, `LIONSUN_ADDRESS=your.domain` (put them before `sh`, e.g. `... | sudo LIONSUN_PORT=7701 sh`).

Useful commands:

```bash
journalctl -u lionsun -f                       # logs
systemctl restart lionsun                      # restart
sudo -u lionsun LIONSUN_DATA=/var/lib/lionsun lionsun-server --set-owner USERNAME   # recover ownership
```

The server runs as its own `lionsun` user, keeps its data in `/var/lib/lionsun`, is capped at 128 MB of RAM and sandboxed by systemd.

---

## نصب سرور (یک دستور)

روی یک VPS لینوکسی ۶۴ بیتی، با کاربر root این دستور را اجرا کنید:

```bash
curl -fsSL https://github.com/EmadNajafi/lionandsun-server/releases/latest/download/install.sh | sudo sh
```

در پایان، **آدرس سرور** و یک **کد مالکیت (OWNER CODE)** نمایش داده می‌شود. در برنامه‌ی Lion and Sun دکمه‌ی **«I set up a new server»** را بزنید و آدرس، کد مالکیت، و نام کاربری و رمز دلخواهتان را وارد کنید. آن حساب مالک سرور می‌شود.

دوستانتان برنامه را دانلود می‌کنند، دکمه‌ی **«+ Join a server»** را می‌زنند و آدرس را وارد می‌کنند.

پورت **7700** را برای **UDP و TCP** در پنل فایروال سرویس‌دهنده‌ی سرورتان باز کنید.

برای به‌روزرسانی، همان دستور را دوباره اجرا کنید؛ حساب‌ها و کانال‌ها حفظ می‌شوند.
