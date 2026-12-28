include ./Makefile.in
ifeq ($(findstring FreeBSD, $(UNIXNAME)), FreeBSD)
	EXTLIBS += -L/usr/local/lib -liconv
endif
CFLAGS += -std=c++11 -I$(OBJ_PATH)
PROG = master_web

$(OBJ_PATH)/console.o: admin.h discovery.h validation.h deployment.h
$(OBJ_PATH)/console.o: journal.h releases.h
$(OBJ_PATH)/console.o: health.h sample.h lifecycle.h rollout.h

.PHONY: check-style
check-style:
	python3 check_style.py
$(OBJ_PATH)/console.o: groups.h group_store.h group_moves.h live_config.h
$(OBJ_PATH)/console.o: help.h
