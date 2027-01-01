#!/bin/bash
# Turns the editor's SVG icons into the PNGs it ships. Run after editing an SVG; needs ImageMagick with librsvg.
set -eu
cd "$(dirname "$0")/../EchelonEditor/Resources"
# ImageMagick's own SVG renderer ("MSVG") gets curves wrong.
magick -list format | grep -qE '^ *SVG .*RSVG' || { echo "ImageMagick has no librsvg (RSVG) support" >&2; exit 1; }

render() {   # render <name> <size> <units of the SVG's viewBox>
    magick -background none -density $((96 * $2 / $3)) "$1.svg" -resize "$2x$2" -strip -define png:exclude-chunks=date,time "PNG32:$1.png"
}

# Drawn without mipmaps, so a PNG is at most about twice the size it is shown at.
for svg in Icons/Flat/*.svg; do
    name=${svg%.svg}
    case ${name##*/} in
        play|pause|stop|restart|step) render "$name" 64 64 ;;
        log_*)                      render "$name" 32 64 ;;
        viewport_*)                 render "$name" 64 64 ;;
        *)                            render "$name" 128 64 ;;
    esac
done
render AppIcon 256 256
