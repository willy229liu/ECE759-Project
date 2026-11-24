CXX ?= c++
CPPFLAGS += -Iinclude
CXXFLAGS ?= -O3 -std=c++17 -Wall -Wextra -Wpedantic -ffp-contract=off
BUILD ?= build
CORE := $(BUILD)/volume.o $(BUILD)/render_scene.o $(BUILD)/render_backends.o $(BUILD)/cpu_renderer.o $(BUILD)/image.o

.PHONY: all test clean
all: $(BUILD)/fog_render

$(BUILD):
	mkdir -p $@

$(BUILD)/%.o: src/%.cpp | $(BUILD)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/fog_render: $(CORE) $(BUILD)/main.o
	$(CXX) $(CXXFLAGS) $^ -o $@

$(BUILD)/test_core: tests/test_core.cpp $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ -o $@

$(BUILD)/render_api: examples/render_api.cpp $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ -o $@

test: $(BUILD)/fog_render $(BUILD)/test_core $(BUILD)/render_api
	$(BUILD)/test_core
	python3 tests/test_cli.py $(BUILD)/fog_render

clean:
	rm -rf $(BUILD)

-include $(wildcard $(BUILD)/*.d)
