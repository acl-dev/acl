.PHONY: all deb clean cl
ifndef PKG_NAME
all:
	$(MAKE) deb PKG_NAME=acl-libs
	$(MAKE) deb PKG_NAME=acl-master
else
all: deb
endif

# Keep the historical default for explicit targets.
PKG_NAME ?= acl-libs

deb:
	@chmod +x control
	@./control pack ${PKG_NAME}

clean cl:
	@rm -rf build
	@rm -f *.deb

