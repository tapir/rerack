LIBS := $(patsubst %/Makefile,%,$(wildcard lib*/Makefile))

.PHONY: all install test test-asan test-plugin clean libs $(LIBS)

all install test test-asan test-plugin:
	$(MAKE) -C rerack-plugin $@

libs: $(LIBS)

$(LIBS):
	$(MAKE) -C $@ build

clean:
	$(MAKE) -C rerack-plugin clean
	@set -e; for lib in $(LIBS); do $(MAKE) -C "$$lib" clean; done
