# Built by packaging/build.sh (rpmbuild -bb, Source0 = the release tarball).
# Release has no %%{?dist}, so one rpm serves Fedora, openSUSE and the rest.
%global debug_package %{nil}
# Qt 6 is optional for the controls and update windows
%global __requires_exclude ^libQt6

Name:           maxeco
Version:        1.5.4
Release:        1
Summary:        Power saving presets and independent hardware controls
License:        MIT
URL:            https://github.com/Kxinha/MaxEco
Source0:        %{name}-%{version}.tar.gz
ExclusiveArch:  x86_64
BuildRequires:  gcc
BuildRequires:  make
Requires:       glibc >= 2.34
Requires:       systemd
Requires:       polkit
Requires:       curl
Recommends:     (qt6-qtbase-gui or libQt6Widgets6)

%description
A power saving slider in the system tray, from 0% (off, everything as usual)
to 100% (the CPU and the graphics cards at the lowest power the hardware
allows), in steps of 10%. Going back to 0% puts everything back exactly as
it was.

The tray program is freestanding C (under 1 MB of memory, no CPU while
idle). A small root helper, started through systemd and allowed by a polkit
rule, changes the CPU frequency limits, the AMD and NVIDIA (through NVML)
graphics card limits and the Nuvoton motherboard fan curves.

%prep
%setup -q

%build
# packaging/build.sh hands over an update window built against the oldest Qt 6, so it runs on all
%{?maxeco_dialog:install -Dm755 %{maxeco_dialog} build/update-dialog}
%{?maxeco_dialog:install -Dm755 $(dirname %{maxeco_dialog})/controls build/controls}
make

%check
tests/t_helper.sh build/maxeco-helper > /dev/null

%install
make install DESTDIR=%{buildroot} PREFIX=/usr
strip --strip-all %{buildroot}/usr/lib/maxeco/maxeco-helper
# %%license below puts the same file in the same place
rm -f %{buildroot}/usr/share/licenses/maxeco/LICENSE
# the update window is there only when Qt 6 was
if [ -e %{buildroot}/usr/lib/maxeco/update-dialog ]; then echo /usr/lib/maxeco/update-dialog; echo /usr/lib/maxeco/controls; fi > dialog.files

%post
systemctl daemon-reload >/dev/null 2>&1 || :

%preun
# removal (not an upgrade): back to Normal while the helper still exists
if [ "$1" -eq 0 ]; then
    systemctl stop maxeco.service >/dev/null 2>&1 || :
fi

%postun
systemctl daemon-reload >/dev/null 2>&1 || :

%files -f dialog.files
%license LICENSE
%doc README.md README.pt-BR.md
/usr/bin/maxeco
%dir /usr/lib/maxeco
/usr/lib/maxeco/maxeco-helper
/usr/lib/maxeco/update.sh
/usr/lib/systemd/system/maxeco.service
/usr/lib/systemd/system/maxeco-level@.service
/usr/lib/systemd/system/maxeco-resume.service
/usr/lib/systemd/system/suspend.target.wants/maxeco-resume.service
/usr/lib/systemd/system/hibernate.target.wants/maxeco-resume.service
/usr/lib/systemd/system/hybrid-sleep.target.wants/maxeco-resume.service
/usr/lib/systemd/system/suspend-then-hibernate.target.wants/maxeco-resume.service
/usr/share/polkit-1/rules.d/50-maxeco.rules
/usr/share/applications/maxeco.desktop
/usr/share/icons/hicolor/scalable/apps/maxeco.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-0.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-10.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-20.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-30.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-40.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-50.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-60.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-70.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-80.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-90.svg
/usr/share/icons/hicolor/scalable/apps/maxeco-tray-100.svg

%changelog
* Tue Dec 22 2026 Kxinha <110578985+Kxinha@users.noreply.github.com> - 1.5.4-1
- Coordinate PC Panel only while controlling motherboard fans

* Sun Dec 20 2026 Kxinha <110578985+Kxinha@users.noreply.github.com> - 1.5.3-1
- Apply profiles without closing the hardware controls window

* Sun Dec 20 2026 Kxinha <110578985+Kxinha@users.noreply.github.com> - 1.5.2-1
- Install and update from packages/ on main on both mirrors

* Sun Dec 20 2026 Kxinha <110578985+Kxinha@users.noreply.github.com> - 1.5.1-1
- Always show the hardware panel and update prompts in English

* Sun Dec 20 2026 Kxinha <110578985+Kxinha@users.noreply.github.com> - 1.5.0-1
- Independent hardware controls and per-component restore

* Fri Dec 11 2026 Kxinha <110578985+Kxinha@users.noreply.github.com> - 1.4.0-1
- levels in percent, 0% (off) to 100% (lowest power) in steps of 10%, instead of Normal, Eco and MaxEco
- every limit goes N% of the way from where it was down to the lowest the hardware accepts
- drivers without an energy preference (acpi-cpufreq) use schedutil below 100% instead of pinning the lowest clock

* Thu Dec 10 2026 Kxinha <110578985+Kxinha@users.noreply.github.com> - 1.3.0-1
- Check for Updates in the menu downloads, checks and installs the new release

* Tue Nov 24 2026 gabrielmf1998 <110578985+gabrielmf1998@users.noreply.github.com> - 1.2.1-1
- new tray icons that light up per level (grey outline, half lit, fully lit with a glow)
- the panel is told to redraw the icon only when the level really changed

* Mon Nov 23 2026 gabrielmf1998 <110578985+gabrielmf1998@users.noreply.github.com> - 1.2.0-1
- Normal, Eco and MaxEco levels instead of on and off, mouse wheel on the icon
- 60 Hz screens are now an option, off by default
- graphics card fans are left as they were
