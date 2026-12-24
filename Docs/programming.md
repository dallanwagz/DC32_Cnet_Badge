## Part 2: Badge Programming

Programming the Microcontroller
1)	Download the badge repo and unzip somewhere on your local drive:
a.	https://github.com/slash128v6/DC32_CNet_Badge
2)	Open the Arduino badge sketch from the Software directory in the Arduino IDE.
3)	Add the following to "Additional Boards Manager URLs" in preferences:
a.	https://espressif.github.io/arduino-esp32/package_esp32_index.json

![](./images/prog1.png)

4)	In Boards Manager search for esp32 and install "esp32 by Espressif Systems" version 2.0.12.

![](./images/prog2.png)

5)	Search for and install the Adafruit Neopixel library version 1.12.0

![](./images/prog3.png)

6)	Install the ESP32-A2DP Bluetooth library version 1.7.4 via Sketch->Include Library->Add ZIP Library. Download the zip from https://github.com/pschatzmann/ESP32-A2DP/archive/refs/tags/v1.7.4.zip. Version 1.8 and later changed the I2S API and will not compile with this sketch.

![](./images/prog4.png)

7) Offer Slash128 a crisp high-five

![](./images/prog5.png)

8)	Set the power switch to USB and connect via USB data cable.

![](./images/prog6.png)

9)	Note the COM port detected in Device Manager and select that port in the Arduino IDE.

![](./images/prog7.png)

10)	Click on the board selection, then “Select other board and port…” and choose ESP32 Dev Module on your connected COM port.

![](./images/prog8.png)

![](./images/prog9.png)

11)	Confirm the upload speed is set to “921600”

![](./images/prog10.png)

12)	Ignore prompts to update libraries or boards. Newer versions are sometimes incompatible.

![](./images/prog11.png)

13)	Click the Upload button to upload the sketch.

![](./images/prog12.png)

![](./images/prog12b.png)

14)	If you want to see the debug messages click “Tools > Serial Monitor” and set the Serial Monitor speed to “921600”. Twice a second it prints the Bluetooth state, volume and the raw reading of each touch pad (a `*` marks a pad that counts as pressed). Readings drop when you touch a pad; if a pad misfires or never triggers, adjust `TOUCH_THRESHOLD` near the top of the sketch. Set `DEBUG_SERIAL` to 0 to turn the messages off.

![](./images/prog13.png)

![](./images/prog13b.png)

## Badge Operation

The power switch selects battery power or USB power. USB power will charge the battery. The battery must be sufficiently charged for battery operation. If the badge does not operate on battery power let it charge via USB. There is a battery “gas gauge” on the charge module that is viewable from the front of the board.

From your phone connect to Bluetooth device “FONY BITMAN”. Sound should play through the speakers and the LED strips should react to the music. The touch pads on the top front of the badge should act as music and volume controls.

### LED modes

The two LED sticks show the same 8 pixels (they share one data line). With no phone connected a blue dot sweeps up and down; when the phone is paused the sticks breathe softly in teal; when muted the bottom pixel glows red. While music plays you get one of seven modes:

| Mode | Look |
|---|---|
| 0 Gradient (default) | green-to-red level bar with a white peak dot that hangs, then drops |
| 1 Classic | the original look: a solid bar that changes to a random colour every 1.5 s |
| 2 Rainbow | a rainbow along the sticks; brightness follows the music and it spins faster when it is loud |
| 3 Comets | each bass beat launches a coloured comet up the sticks |
| 4 Spectrum | each pixel is one frequency band, bass at the bottom (red) to treble at the top (blue); loud bands glow towards white |
| 5 Bass pulse | the whole stick thumps with the bass and changes colour on every beat; treble shifts the hue |
| 6 Mirror | the bass pushes a coloured bar out from the centre both ways; treble glitters in the pixels outside it |

Hold **Fwd** for about a second to go to the next mode, or **Rwd** for the previous one; the sticks briefly show the mode number in purple, and the badge remembers it after power-off. A quick tap on Fwd/Rwd still skips tracks (on release). Tapping volume or mute briefly shows the volume as a white bar.

![](./images/prog14.png)