CC = arm-linux-gnueabihf-gcc
CFLAGS = -mcpu=cortex-a7 -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard \
         -O3 -fomit-frame-pointer -fPIC -Wall -Wextra -Wno-unused-parameter -std=gnu11
LDFLAGS = -shared -lmi_ao -lmi_sys -lmi_common -lcam_os_wrapper -lpthread -lm -ldl

SRCS = miyoo_video.c miyoo_audio.c miyoo_input_sys.c
OUT  = libpeggle_miyoo.so
OPT  = peggle_opt

all: $(OUT) $(OPT)

$(OUT): $(SRCS) peggle_miyoo.h mtex_format.h
	$(CC) $(CFLAGS) -o $(OUT) $(SRCS) $(LDFLAGS)
	arm-linux-gnueabihf-strip --strip-unneeded $(OUT)

$(OPT): peggle_opt.c mtex_format.h
	$(CC) -mcpu=cortex-a7 -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard \
	      -O3 -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -std=gnu11 \
	      -o $(OPT) peggle_opt.c -lm
	arm-linux-gnueabihf-strip --strip-all $(OPT)

clean:
	rm -f $(OUT) $(OPT)
