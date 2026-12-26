# Spec file of greet: the RPM counterpart of debian/.
# The version can be set from the command line: rpmbuild --define "ver 1.1"
%{!?ver:%global ver 1.0}
Name:           greet
Version:        %{ver}
Release:        1%{?dist}
Summary:        Print a greeting read from /etc/greet.conf
License:        MIT
URL:            https://example.org/greet
Source0:        greet-%{version}.tar.gz

%description
A tiny example package for the chapter about packages.
This one is built from source with rpmbuild.

# Unpack Source0 and cd into greet-1.0/.
%prep
%autosetup

# %%{optflags} and %%{?build_ldflags}: the distribution's compiler flags
# (empty build_ldflags here: Ubuntu has no Fedora-style rpm config).
%build
%make_build VERSION=%{version} CFLAGS="%{optflags}" LDFLAGS="%{?build_ldflags}"

# Install into the build root, as DESTDIR did for the .deb.
%install
%make_install PREFIX=%{_prefix} SYSCONFDIR=%{_sysconfdir} VERSION=%{version}

# Scriptlets: $1 is the number of versions installed after the operation.
%pre
echo "greet %%pre: $1"

%post
echo "greet %%post: $1"

%preun
echo "greet %%preun: $1"

%postun
echo "greet %%postun: $1"

%files
%{_bindir}/greet
%config(noreplace) %{_sysconfdir}/greet.conf

%changelog
* Fri Dec 25 2026 Linux Inside Book <book@example.org> - 1.0-1
- Initial packaging for the "Linux Inside" book.
