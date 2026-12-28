.PHONY: all pkg clean cl
ifndef PKG_NAME
all:
	$(MAKE) pkg PKG_NAME=acl-libs
	$(MAKE) pkg PKG_NAME=acl-master
else
all: pkg
endif

# Keep the historical default for explicit targets.
PKG_NAME ?= acl-libs

pkg:
	@chmod +x control
	@./control pack ${PKG_NAME}

install-libs:
	sudo installer -pkg acl-libs-3.6.6-0-macos.pkg -target /

clean cl:
	@rm -rf build
	@rm -f *-macos.pkg

