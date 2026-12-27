# Shortcuts for the usual CMake commands. Run "make help" for the list.
BUILD_DIR  ?= build
BUILD_TYPE ?= Release
JOBS       ?= $(shell nproc)
CMAKE_ARGS ?=
IMAGE      ?= debian:12
VM_DIR     ?= $(HOME)/.cache/usb-swiss-knife-vm

.DEFAULT_GOAL := build
.PHONY: help configure build test sanitize coverage screenshots format lint container simulation pdf translations install uninstall clean usb-specs

help: ## Show this help
	@awk -F ':.*## ' '/^[a-z-]+:.*## / { printf "  %-14s %s\n", $$1, $$2 }' $(MAKEFILE_LIST)

configure: ## Generate the build system
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) $(CMAKE_ARGS)

build: configure ## Build the programs and the tests
	cmake --build $(BUILD_DIR) --parallel $(JOBS)

test: build ## Run every test
	ctest --test-dir $(BUILD_DIR) --parallel $(JOBS) --output-on-failure

sanitize: ## Run the tests with AddressSanitizer and UBSan
	$(MAKE) test BUILD_DIR=$(BUILD_DIR)-asan BUILD_TYPE=Debug CMAKE_ARGS=-DUSK_SANITIZERS=ON

coverage: ## Measure the test coverage (needs lcov)
	$(MAKE) test BUILD_DIR=$(BUILD_DIR)-coverage BUILD_TYPE=Debug CMAKE_ARGS=-DUSK_COVERAGE=ON
	lcov --quiet --capture --directory $(BUILD_DIR)-coverage --output-file $(BUILD_DIR)-coverage/all.info
	lcov --extract $(BUILD_DIR)-coverage/all.info '$(CURDIR)/src/*' --output-file $(BUILD_DIR)-coverage/src.info

screenshots: configure ## Regenerate docs/images
	cmake --build $(BUILD_DIR) --parallel $(JOBS) --target screenshots
	QT_QPA_PLATFORM=offscreen $(BUILD_DIR)/tests/screenshots docs/images

format: ## Format the C++ sources
	clang-format -i $$(find src tests -name '*.cpp' -o -name '*.h')

lint: ## Check the shell scripts
	shellcheck -x -S warning scripts/*.sh tests/scripts/*.sh tests/simulation/*.sh

container: ## Full installation cycle in a container (IMAGE=debian:12)
	tests/scripts/test_container.sh $(IMAGE)

simulation: build ## Real operations on simulated USB drives, in a virtual machine
	tests/simulation/vm.py --work $(VM_DIR) prepare
	tests/simulation/vm.py --work $(VM_DIR) run $(BUILD_DIR)/src

pdf: ## Build docs/architecture.pdf
	tools/docs/build_pdf.py

usb-specs: ## Download the USB specifications (for this computer only)
	tools/docs/fetch_usb_docs.py specs

translations: ## Extract the new texts and verify the languages
	tools/translations.py update
	tools/translations.py check

install: ## Install the dependencies and the program
	scripts/install.sh

uninstall: ## Undo the installation
	scripts/uninstall.sh

# A directory is deleted only if CMake created it for this project, and if it does not contain the sources.
clean: ## Delete the build directories
	@for dir in "$(BUILD_DIR)" "$(BUILD_DIR)-asan" "$(BUILD_DIR)-coverage"; do \
		[ -d "$$dir" ] || continue; \
		path=$$(cd "$$dir" && pwd -P) || exit 1; \
		case "$$(pwd -P)/" in "$$path"/*) echo "Refused: $$dir contains the sources" >&2; exit 1;; esac; \
		if ! grep -qxF "CMAKE_HOME_DIRECTORY:INTERNAL=$(CURDIR)" "$$path/CMakeCache.txt" 2>/dev/null; then \
			echo "Refused: $$dir is not a build directory of this project" >&2; exit 1; \
		fi; \
		echo "Deleting $$path"; \
		rm -rf -- "$$path" || exit 1; \
	done
