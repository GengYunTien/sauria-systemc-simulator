IMAGE     := sauria-systemc-dev:latest
CONTAINER := sauria-dev
BUILD_DIR := build

.PHONY: docker-build dev test-sim-build clean test

docker-build:
	docker build -t $(IMAGE) .

dev:
	docker run -it --rm \
	  --name $(CONTAINER) \
	  -v $(PWD):/workspace/sauria-systemc-simulator \
	  $(IMAGE)

SAURIA_ROOT    := $(CURDIR)/3rdparty/sauria
SAURIA_SIM_DIR := $(SAURIA_ROOT)/test/verilator

# Compile Verilator RTL simulator
test-sim-build:
	RTL_DIR=$(SAURIA_ROOT)/RTL \
	PULP_DIR=$(SAURIA_ROOT)/pulp_platform \
	version=FP16_8x16 \
	$(MAKE) -C $(SAURIA_SIM_DIR)

# RTL reference trace for the replay test:  new.vcd -> traces/trace_<N>.{bin,names}
# new.vcd comes from running the Verilator simulator (see README).
# Traces live outside build/ so that "make clean" does not throw them away.
VCD          := $(SAURIA_SIM_DIR)/new.vcd
TRACE_CYCLES ?= 8000
TRACE_DIR    := traces
TRACE        := $(TRACE_DIR)/trace_$(TRACE_CYCLES)

trace: $(TRACE).bin

$(TRACE).bin: $(VCD)
	mkdir -p $(TRACE_DIR)
	python3 scripts/vcd_to_trace.py $(VCD) -o $(TRACE_DIR)/trace.npz --max-cycles $(TRACE_CYCLES)
	python3 scripts/trace_to_bin.py $(TRACE_DIR)/trace.npz -o $(TRACE)

# Override on the command line if SystemC is installed elsewhere.
SYSTEMC_CMAKE_DIR ?= /opt/systemc/lib/cmake/SystemCLanguage

$(BUILD_DIR)/Makefile:
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Debug \
	      -DSystemCLanguage_DIR=$(SYSTEMC_CMAKE_DIR)

test: $(BUILD_DIR)/Makefile
	cmake --build $(BUILD_DIR)
	ctest --test-dir $(BUILD_DIR) --output-on-failure

clean:
	rm -rf $(BUILD_DIR)