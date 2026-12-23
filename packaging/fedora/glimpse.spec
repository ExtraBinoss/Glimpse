# Local binary packages built by scripts/package-fedora from a validated staging tree.
%global debug_package %{nil}
%global _build_id_links none
%global appdir %{_libexecdir}/glimpse

Name: glimpse-preview
Version: 0.1.0
Release: 1%{?dist}
Summary: Preview local files with Glimpse
License: LicenseRef-Unspecified
ExclusiveArch: x86_64
Requires: python3
Requires: bubblewrap
Requires: libarchive
Requires: poppler-glib
Requires: json-glib
Recommends: /usr/bin/pdfinfo
Recommends: /usr/bin/ffprobe
Recommends: libexif
Recommends: /usr/bin/gs
Recommends: /usr/bin/timeout
Recommends: /usr/bin/prlimit
Requires: /usr/bin/gdbus
Requires: gtk4 >= 4.12

%description
Standalone preview and optional per-user Nautilus integration.
Install glimpse-player or glimpse-viewer3d to enable the matching preview.

%package -n glimpse-editor
Summary: Glimpse UTF-8 editor
Requires: gtk4 >= 4.12

%description -n glimpse-editor
Standalone GTK text editor.

%package -n glimpse-player
Summary: Glimpse audio and video player
Requires: gtk4 >= 4.12

%description -n glimpse-player
Standalone media player and media preview module for Glimpse.

%package -n glimpse-viewer3d
Summary: Glimpse 3D viewer
Requires: gtk4 >= 4.12

%description -n glimpse-viewer3d
Standalone model viewer and 3D preview module for Glimpse.

%install
mkdir -p "%{buildroot}"
cp -a "%{_sourcedir}/usr" "%{buildroot}/"

%files
%{_bindir}/glimpse
%{_bindir}/glimpse-nautilus
%dir %{appdir}
%{appdir}/glimpse
%dir %{appdir}/engines
%{appdir}/engines/formats.so
%{appdir}/engines/extensions.so
%{_datadir}/applications/io.github.glimpse.Preview.desktop
%{_datadir}/icons/hicolor/*/apps/io.github.glimpse.Preview.png

%files -n glimpse-editor
%{_bindir}/glimpse-editor
%{_datadir}/applications/io.github.glimpse.Editor.desktop

%files -n glimpse-player
%{_bindir}/glimpse-player
%dir %{appdir}
%dir %{appdir}/engines
%{appdir}/engines/player.so
%{_datadir}/applications/io.github.glimpse.Player.desktop

%files -n glimpse-viewer3d
%{_bindir}/glimpse-viewer3d
%dir %{appdir}
%dir %{appdir}/engines
%{appdir}/engines/viewer3d.so
%{_datadir}/applications/io.github.glimpse.Viewer3D.desktop
