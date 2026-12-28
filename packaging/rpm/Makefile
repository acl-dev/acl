.PHONY: all libs tar clean cl
ifndef PKG_NAME
all:
	$(MAKE) libs PKG_NAME=acl-libs
	$(MAKE) libs PKG_NAME=acl-master
else
all: libs
endif

# Keep the historical default for explicit targets.
PKG_NAME ?= acl-libs

PKG_VERSION = $(shell grep '^Version:' $(PKG_NAME).spec | awk '{print $$2}')

PWD = $(shell pwd)

$(shell chmod +x control)
DEBUGINFO=$(shell ./control debuginfo )

debuginfo:
tar:
	@./control pack ${PKG_NAME}

libs: tar
	@mkdir -p BUILD BUILDROOT SRPMS SPECS
	@rpmbuild --define "_topdir ${PWD}" --define "_sourcedir ${PWD}" \
		--define "_rpmdir ${PWD}" ${DEBUGINFO} -bb $(PKG_NAME).spec
	@echo Binary PRM for $(PKG_NAME) has been created under ${PWD}/ \
		`rpm --eval '%{_arch}'`

clean cl:
	@rm -rf $(PKG_NAME)-$(PKG_VERSION)
	@rm -rf *.tar.gz
	@rm -rf BUILD BUILDROOT SRPMS SPECS `rpm --eval '%{_arch}'`
