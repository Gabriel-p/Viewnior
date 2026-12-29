# Viewnior - Fast and elegant image viewer

> **This is an unofficial GTK 4 port of [Viewnior](https://github.com/hellosiyan/Viewnior)**, made by [Gabriel-p](https://github.com/Gabriel-p) in December 2026 from version 1.8. Siyan Panayotov is the initial developer of Viewnior, up to version 1.8, and is not involved in this port, which continues with its own version numbers. See [NEWS](NEWS) for what has changed.

This is Viewnior, an image viewer program. Created to be simple, fast and elegant. Its minimalistic interface provides more screenspace for your images. Among its features are:

  * Fullscreen & Slideshow
  * Rotate, flip, crop, save, delete images
  * Animation support
  * Browse only selected images
  * Navigation window
  * EXIF and IPTC metadata
  * Simple interface
  * Configurable mouse actions

The code that shows images (`src/uni-*`) descends from the GtkImageView library by Björn Lindqvist. It was rewritten for GTK 4.

## Requirements

  * GTK 4.12 or later
  * gdk-pixbuf 2.40 or later (its loaders decide which image formats can be opened)
  * Exiv2 0.27 or later
  * To build: Meson 0.62 or later, Ninja, a C and a C++17 compiler, gettext

On Debian and Ubuntu:

    sudo apt install build-essential meson gettext desktop-file-utils libgtk-4-dev libexiv2-dev

## Installation

    meson setup builddir --buildtype=release --prefix=/usr/local
    ninja -C builddir
    meson test -C builddir
    sudo ninja -C builddir install

To install for yourself only, use `--prefix=$HOME/.local` and leave out `sudo`.

## Drawing

Viewnior draws on the CPU, because for an image viewer that starts faster and takes less memory than using the graphics card. Only if a monitor has more than about 4 million pixels, it leaves the choice to GTK. To choose yourself, set the environment variable `VIEWNIOR_RENDERER` to a value that GTK accepts for `GSK_RENDERER`, such as `gl`, `ngl`, `vulkan` or `cairo`.

## How to report issues

Please report any issues you find: <https://github.com/Gabriel-p/Viewnior/issues>.

## License

This program is released under the terms of the [GNU General Public License](https://opensource.org/licenses/gpl-3.0.html).
