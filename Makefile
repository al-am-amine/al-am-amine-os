# AL-AM-AMINE — thin wrapper: the build itself lives in tools/build.sh
# (so it also works where make is missing, e.g. Git Bash on Windows).
#   make          every on-device program into out/
#   make check    unit tests (vault crypto, audio DSP)
#   make boot STOCK=stock-boot.img   boot image from your phone's stock image
#   make clean
all:
	bash tools/build.sh
check:
	bash tools/build.sh check
boot:
	bash tools/build-boot.sh $(STOCK)
clean:
	rm -rf out
.PHONY: all check boot clean
