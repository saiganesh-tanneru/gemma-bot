CC ?= gcc
CFLAGS ?= -std=c11 -Wall -Wextra -O2
INC := -I../components/gemma_logic/include
SRC := ../components/gemma_logic/face.c ../components/gemma_logic/gemma_ritual.c \
       ../components/gemma_logic/gemma_charge.c ../components/gemma_logic/stir_chirp.c \
       ../components/gemma_logic/wakeword.c ../components/gemma_logic/gemma_radio.c

.PHONY: test previews

test: test_ritual test_radio
	./test_ritual
	./test_radio

test_ritual: test_ritual.c $(SRC)
	$(CC) $(CFLAGS) $(INC) -o $@ test_ritual.c $(SRC) -lm

test_radio: test_radio.c $(SRC)
	$(CC) $(CFLAGS) $(INC) -DWW_FIX_DIR=\"../wakeword/fixtures\" -o $@ test_radio.c $(SRC) -lm

render_faces: render_faces.c ../components/gemma_logic/face.c
	$(CC) $(CFLAGS) $(INC) -o $@ render_faces.c ../components/gemma_logic/face.c -lm

previews: render_faces
	mkdir -p /tmp/gemma-faces
	./render_faces /tmp/gemma-faces
