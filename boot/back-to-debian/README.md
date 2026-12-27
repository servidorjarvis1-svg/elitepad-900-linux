# Always back to Debian

The firmware starts Windows after a power cut, and this tablet has them each time it
leaves the dock, because its battery is dead. A task of Windows sends it back to Debian.

- `a-debian.cmd` goes to `C:\ubuntu\friday-dev\`, with the GUID of your own boot entry
  (`bcdedit /enum firmware`) in place of `{LINUX_BOOT_GUID}`. `task.ps1`, run once as
  administrator, starts it at each boot as SYSTEM, nobody has to log in.
- `a-windows` in Debian (`/usr/local/sbin`) reboots and **stays** in Windows that time.
- `boot-ok.service` tells that Debian arrived. After three attempts without it, Windows
  stays, so a broken Debian does not leave the tablet going round.

Tested: a plain restart of Windows ends in Debian after 99 s without touching anything,
and with the mark of `a-windows` it stays in Windows. The three attempts are not tested.
