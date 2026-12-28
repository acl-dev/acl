include ./Makefile.in
ifeq ($(findstring FreeBSD, $(UNIXNAME)), FreeBSD)
	EXTLIBS += -L/usr/local/lib -liconv
endif
CFLAGS += -std=c++11 -I$(OBJ_PATH)
PROG = master_web

$(OBJ_PATH)/main.o: $(OBJ_PATH)/web_assets.h
$(OBJ_PATH)/web_assets.h: embed.py web/index.html web/style.css web/app.js web/en.js
	python3 embed.py $@
$(OBJ_PATH)/console.o: admin.h discovery.h validation.h deployment.h
$(OBJ_PATH)/console.o: journal.h releases.h
$(OBJ_PATH)/console.o: health.h sample.h lifecycle.h rollout.h

.PHONY: check-style
check-style: $(OBJ_PATH)/web_assets.h
	python3 check_style.py
$(OBJ_PATH)/console.o: groups.h group_store.h group_moves.h
