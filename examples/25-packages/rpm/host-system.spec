# An empty package that only declares capabilities: it stands for the
# glibc and the shell of the host in our private rpm database.
Name:           host-system
Version:        1
Release:        1
Summary:        Capabilities provided by the host system
License:        MIT
BuildArch:      noarch
Provides:       /bin/sh
Provides:       rtld(GNU_HASH)
Provides:       libc.so.6()(64bit)
Provides:       libc.so.6(GLIBC_2.2.5)(64bit)
Provides:       libc.so.6(GLIBC_2.3.4)(64bit)
Provides:       libc.so.6(GLIBC_2.4)(64bit)
Provides:       libc.so.6(GLIBC_2.34)(64bit)

%description
Declares what the host already has, so that rpm can check dependencies.

%files
