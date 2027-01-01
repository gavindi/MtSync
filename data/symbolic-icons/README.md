# Symbolic icons

Fallback copies of the symbolic icons Mt. Sync uses, for icon themes that lack
them. A symbolic icon in the user's theme takes precedence; a theme's full-colour
icon of the same name does not.

Unmodified files from [adwaita-icon-theme](https://download.gnome.org/sources/adwaita-icon-theme/) 51.0,
by the [GNOME Project](https://www.gnome.org), licensed under either the GNU LGPL v3 or
[CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/).

The exception is `mtsync-filter-symbolic.svg` (a funnel), which was drawn for Mt. Sync
because adwaita-icon-theme has no filter icon. It has the same licence as Mt. Sync.

When the code uses a new `-symbolic` icon name, add its SVG here and list it in
`data/mtsync.gresource.xml`. Icons with an `-rtl` variant need both files.
