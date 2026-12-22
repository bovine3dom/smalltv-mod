---
title: Remote PNG
description: Show a PNG from an HTTPS or HTTP server at a set interval.
---

Use **Remote PNG** for a dashboard that your server draws. The device reads the image directly from the server.

1. On ESP32, use HTTPS with a Let's Encrypt certificate. Give the display access to a time server (NTP). It checks the server name, certificate chain and dates before it sends the URL. For plain HTTP, use a trusted network or VPN.
2. Open the device settings. Select **Display → Mode → Remote PNG**.
3. Enter the complete image URL. For example, use `https://example.org/smalltv/?key=DEVICE_SECRET` with smalltv-piccies. Replace the address and secret.
4. Set the interval from 5 to 3600 seconds. The default is 60 seconds.
5. Select **Save settings**.

For SDC2, build with `pio run -e smalltv_c2_sdc2`. Follow the [SDC2 installation procedure](/smalltv-mod/getting-started/flashing/#the-sdc2-board) for a stock display. Use `.pio/build/smalltv_c2_sdc2/firmware.bin` for the application upload after migration. The SDC2 fork checks the dashboard server for settings and updates every five minutes. The **System** tab shows the ID and check status. It also accepts manual updates.

The settings page, configuration API and backup show the complete URL. To remove the URL, clear the field and save the settings.

## Server response

Send a non-interlaced, 8-bit RGB PNG with a width and height of 240 pixels. Set `Content-Length` to the exact file size. The limit is 24,000 bytes. Use a direct URL with a path. The display fetches the image at the interval you set.

The server can include an `ETag`. The display sends the tag in `If-None-Match` on its next request. Send HTTP 304 to keep the current image.

The display checks the image before it draws the first pixel. If a download fails, the display tries again after 5 seconds, then 10 seconds, then 20 seconds. The refresh interval limits each wait. A crossed-out computer marks a failed request while Wi-Fi is connected. A crossed-out Wi-Fi icon marks a lost local connection. The display keeps the last image until a fresh frame clears the icon. It saves a snapshot every 15 minutes for recovery after a power cut.
