# Drumbox

A drum and synth engine for a Raspberry Pi 3 on a norns shield. The Octatrack sequences it, and a BeatStep Pro edits the screen. Sound comes from the norns outputs.

The working branch is `bsp-and-storage`. `main` is the earlier kick and SID snapshot.

The user manual, with the BeatStep Pro layout, is [docs/manual.html](docs/manual.html) (open it in a browser). For the code, start with [docs/handover.md](docs/handover.md). The BeatStep Pro template and the Octatrack wiring are in [docs/beatstep-pro-setup.md](docs/beatstep-pro-setup.md).

```sh
# Desktop simulator (macOS or Linux)
cmake -S . -B build && cmake --build build
./build/drumbox

# Bare metal, once per machine, then each time the kernel changes
scripts/setup-pi.sh
scripts/build-pi.sh
```

`scripts/build-pi.sh` writes the SD card files to `dist/sdcard/`. Copy that folder onto the card. Best is a card erased as one FAT32 partition (macOS: `diskutil eraseDisk FAT32 DRUMBOX MBRFormat /dev/diskN`): recordings get the whole card. On the norns card's own FAT `boot` partition there is room for about a minute of recording.
