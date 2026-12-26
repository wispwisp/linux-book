# Examples for chapter 25 "Packages and package managers".
# Everything works as an ordinary user: packages are built with
# --root-owner-group / rootless dpkg-buildpackage / rpmbuild in build/, and
# installed only into private roots below build/ (never into the system).
# No network access is needed: repositories are local directories.
CFLAGS ?= -O2 -Wall -Wextra
B      := build
TOOLS  := $(B)/arls $(B)/truncmap $(B)/vercmp $(B)/rpmhdr $(B)/cpiols

all: $(TOOLS) debs dsc rpms apks

$(B):
	mkdir -p $@

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

# --- .deb built by hand with dpkg-deb ---------------------------------------
DEBS := $(B)/greet_1.0_amd64.deb $(B)/greet_1.1_amd64.deb
debs: $(DEBS)

$(B)/greet_%_amd64.deb: mkdeb.sh deb/* greet/* | $(B)
	./mkdeb.sh $* $(B)

# --- source package and .deb built with dpkg-buildpackage --------------------
DSC := $(B)/dsc/greet_1.0-1_amd64.deb
dsc: $(DSC)

$(DSC): mkdsc.sh debian/* debian/source/* greet/* | $(B)
	./mkdsc.sh $(B) > $(B)/dsc.log 2>&1 || { tail -20 $(B)/dsc.log; exit 1; }

# --- RPMs built with rpmbuild in build/rpmbuild ------------------------------
RPMDIR := $(B)/rpmbuild/RPMS/x86_64
RPMS := $(RPMDIR)/greet-1.0-1.x86_64.rpm $(RPMDIR)/greet-1.1-1.x86_64.rpm
rpms: $(RPMS)

$(RPMDIR)/greet-%-1.x86_64.rpm: mkrpm.sh rpm/* greet/* deb/greet.conf-1.1 | $(B)
	./mkrpm.sh $* $(B) > $(B)/rpm-$*.log 2>&1 || { tail -20 $(B)/rpm-$*.log; exit 1; }

# --- Alpine packages (v2 by hand, v3 with apk mkpkg) and a signed index -----
APKIDX := $(B)/apk/repo/Packages.adb
apks: $(APKIDX)

$(APKIDX): apk/* greet/* deb/greet.conf-1.1 | $(B)
	apk/mkapk.sh $(B) > $(B)/apk.log 2>&1 || { tail -20 $(B)/apk.log; exit 1; }

test: all
	./test-deb.sh $(B)
	./test-replace.sh $(B)
	./test-versions.sh $(B)
	./test-apt.sh $(B)
	./test-rpm.sh $(B)
	./test-apk.sh $(B)

clean:
	rm -rf $(B)

.PHONY: all debs dsc rpms apks test clean
