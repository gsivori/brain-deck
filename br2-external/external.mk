include $(sort $(wildcard $(BR2_EXTERNAL_BRAIN_DECK_PATH)/package/*/*.mk))

# flite (text to speech, on /data via images/extras): only US English and the
# kal16 voice (br2-external/patches/flite/0001-add-deck-voice-set.patch).
FLITE_CONF_OPTS += --with-langvox=deck
