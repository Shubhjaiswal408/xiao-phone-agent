"""A pretend Android phone: answers the shell commands the XIAO sends and draws simple screens. Needs: pip install pillow"""

import io
import re
import shlex

from PIL import Image, ImageDraw, ImageFont

W, H = 1080, 2400
APPS = {"Phone": "#1a8f3c", "Settings": "#666", "Calculator": "#e67e22", "Clock": "#2457c5"}
ROWS = ["Network & internet", "Wi-Fi", "Bluetooth", "Battery", "Display"]


class FakePhone:
    def __init__(self, sdk=34):
        self.sdk, self.screen, self.log, self.wifi, self.typed = sdk, "home", [], False, ""

    def targets(self):
        if self.screen == "home":
            return {n: (120 + 230 * i, 1500, 290 + 230 * i, 1670) for i, n in enumerate(APPS)}
        if self.screen == "Settings":
            return {n: (40, 420 + 190 * i, 1040, 590 + 190 * i) for i, n in enumerate(ROWS)}
        return {"toggle": (860, 420, 1020, 510)} if self.screen == "Wi-Fi" else {}

    def png(self):
        im = Image.new("RGB", (W, H), "#123" if self.screen == "home" else "#fff")
        d, font = ImageDraw.Draw(im), lambda n: ImageFont.load_default(n)
        d.text((60, 40), "10:30", "#888", font(44))
        if self.screen != "home":
            d.text((60, 220), self.screen, "#000", font(90))
        for name, (x1, y1, x2, y2) in self.targets().items():
            if self.screen == "home":
                d.rounded_rectangle((x1, y1, x2, y2), 40, APPS[name])
                d.text(((x1 + x2) / 2, y2 + 40), name, "#fff", font(38), anchor="mm")
            elif name == "toggle":
                d.text((60, 430), "Use Wi-Fi", "#000", font(56))
                d.rounded_rectangle((x1, y1, x2, y2), 45, "#2457c5" if self.wifi else "#bbb")
                d.ellipse((x2 - 85, y1 + 5, x2 - 5, y2 - 5) if self.wifi else (x1 + 5, y1 + 5, x1 + 85, y2 - 5), "#fff")
            else:
                d.text((x1 + 40, y1 + 50), name, "#000", font(56))
                d.line((x1, y2, x2, y2), "#ddd", 3)
        out = io.BytesIO()
        im.save(out, "PNG", compress_level=1)
        return out.getvalue()

    def run(self, *args, timeout=15):
        if args[0] == "devices":
            return b"List of devices attached\r\nFAKE123\tdevice\r\n\r\n"
        if args[-1] == "screencap -p":
            return b"[Warning] Multiple displays were found\n" + self.png()
        if "getprop" in args[-1]:
            return f"{self.sdk}\r\n".encode()
        for part in args[-1].split("; "):
            self.log.append(part)
            words = shlex.split(part)
            if words[1:3] in (["keyevent", "3"], ["keyevent", "4"]):
                self.screen = "Settings" if words[2] == "4" and self.screen == "Wi-Fi" else "home"
            elif words[1] == "text":
                self.typed += words[2].replace("%s", " ")
            elif words[1] == "tap":
                x, y = map(int, words[2:4])
                hit = next((n for n, b in self.targets().items() if b[0] <= x <= b[2] and b[1] <= y <= b[3] + 70), None)
                if hit == "toggle":
                    self.wifi = not self.wifi
                elif hit and (self.screen == "home" or re.match("Wi-Fi", hit)):
                    self.screen = hit
        return b""

