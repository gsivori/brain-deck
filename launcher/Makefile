CFLAGS ?= -O2
CFLAGS += -Wall -Wextra

all: deck deckd deck-term deck-voice deck-dm

%: %.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

clean:
	rm -f deck deckd deck-term deck-voice deck-dm

.PHONY: all clean

deck-voice: deck-voice.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< -lm
