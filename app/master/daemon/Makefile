include ./Makefile.in
PROG = acl_master

# Check handwritten daemon sources, including the resource migration modules.
STYLE_DIRS := . master manage manage/action trigger json
STYLE_FILES := $(foreach dir,$(STYLE_DIRS),\
	$(wildcard $(dir)/*.cpp $(dir)/*.h $(dir)/*.inc))

.PHONY: check-style
check-style:
	@python3 ../tools/master_web/check_style.py \
		$(filter-out %.gson.cpp %.gson.h,$(STYLE_FILES))
