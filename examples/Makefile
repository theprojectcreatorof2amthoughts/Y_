GYY = gyy
CFLAGS = -Wall -Wextra -O2

all: test

clean: 
	rm -f test

test: adequit_demo.ysrc quicktools.yaq
	$(GYY) adequit_demo.ysrc quicktools.yaq $(CFLAGS) -o test