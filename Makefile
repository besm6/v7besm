#
# make
# make all   -- build everything
#
# make test  -- build all unit tests, do not run
#
# make run   -- run the unit tests
#
# make web   -- assemble the website into build/web/ (braam/README.md)
#
# make serve -- ...and serve it at http://localhost:8080/
#
# make clean -- remove build files
#
# To reconfigure for Debug build:
#   make clean; make debug; make
#
all:    build
	$(MAKE) -Cbuild $@

test:   build
	$(MAKE) -Cbuild build_tests

run:    test
	ctest --test-dir build --progress

# BESM-6 Unix in a browser tab.  Needs braam-core and braam-apps built beside
# this tree; braam/CMakeLists.txt says what it looks for and says so when it is
# not there.
web serve: build
	$(MAKE) -Cbuild $@

install: all
	@prefix=$$( [ -d "$$HOME/.local" ] && echo "$$HOME/.local" || echo /usr/local ); \
	echo "Installing to $$prefix"; \
	cmake --install build --prefix "$$prefix"

clean:
	rm -rf build

build:
	mkdir $@
	cmake -B$@ -DCMAKE_BUILD_TYPE=RelWithDebInfo

debug:
	mkdir build
	cmake -Bbuild -DCMAKE_BUILD_TYPE=Debug
