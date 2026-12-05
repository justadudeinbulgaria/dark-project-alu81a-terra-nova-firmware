VIA_ENABLE = yes
VIAL_ENABLE = yes
VIALRGB_ENABLE = yes
QMK_SETTINGS = yes
LTO_ENABLE = yes

TAP_DANCE_ENABLE = yes
COMBO_ENABLE = yes
KEY_OVERRIDE_ENABLE = yes
CAPS_WORD_ENABLE = yes
REPEAT_KEY_ENABLE = yes
LAYER_LOCK_ENABLE = yes
DYNAMIC_MACRO_ENABLE = yes

# Linker wrapper on raw_hid_receive enables Hardware Safe Mode (Fn + S) USB write-lock
# without touching the vial-qmk submodule.
LDFLAGS += -Wl,--wrap=raw_hid_receive

RGB_MATRIX_CUSTOM_USER = yes
DEBOUNCE_TYPE = custom

SRC += \
    custom_debounce.c \
    socd.c \
    movement_trainer.c \
    rgb_shaders.c \
    rawhid_vendor.c
