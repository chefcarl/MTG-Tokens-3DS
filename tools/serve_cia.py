#!/usr/bin/env python3
"""
serve_cia.py - install the app on your 3DS by scanning a QR code with FBI.

1. Build the CIA first:   make cia
2. Run:                   python3 tools/serve_cia.py
3. On the 3DS (same Wi-Fi network): open FBI -> Remote Install -> Scan QR Code,
   and point the camera at the QR code. FBI downloads and installs the CIA.
4. Press Ctrl+C here when the install has finished.

The QR code is shown in this window and saved as cia_qr.png. It needs the
"qrcode" package: pip3 install "qrcode[pil]"   (without it, the address is still
printed, and you can type it into FBI's Remote Install -> Receive URL(s)).
"""

import functools
import http.server
import os
import socket
import sys
import urllib.parse

PORT = 8000


def lan_ip():
    """The address other devices on your Wi-Fi can reach this computer at."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))  # no traffic is sent
        return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        s.close()


def main():
    cia = sys.argv[1] if len(sys.argv) > 1 else "mtgtokens.cia"
    if not os.path.isfile(cia):
        sys.exit(f"Can't find {cia}. Run 'make cia' first (or pass the .cia path).")
    folder, name = os.path.split(os.path.abspath(cia))

    url = f"http://{lan_ip()}:{PORT}/{urllib.parse.quote(name)}"
    print(f"\nServing {name} at:\n  {url}\n")

    try:
        import qrcode
        qr = qrcode.QRCode(border=2)
        qr.add_data(url)
        qr.make(fit=True)
        qr.print_ascii(invert=True)
        qr.make_image().save("cia_qr.png")
        print("\n(also saved as cia_qr.png)")
    except ImportError:
        print('No QR code: run  pip3 install "qrcode[pil]"  and try again,')
        print("or type the address above into FBI -> Remote Install -> Receive URL(s).")

    print("\nOn the 3DS: FBI -> Remote Install -> Scan QR Code. Ctrl+C here when done.\n")
    handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=folder)
    with http.server.ThreadingHTTPServer(("", PORT), handler) as httpd:
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            print("\nStopped.")


if __name__ == "__main__":
    main()
