CXX      := g++
CXXFLAGS := -Wall -O3 -Wextra -g -std=c++23 -I./wff -I./evaluator -MMD -MP

SRCS       := main.cpp wff/validator.cpp evaluator/evaluator.cpp wff/tree_to_str.cpp \
              cnf/converting_functions.cpp cnf/cnf.cpp validity/validity.cpp \
              tseiten/tseitin.cpp dpll/dpll.cpp cdcl/cdcl.cpp count/count.cpp
OBJS       := $(SRCS:.cpp=.o)
DEBUG_OBJS := $(SRCS:.cpp=.debug.o)
DEPS       := $(OBJS:.o=.d) $(DEBUG_OBJS:.o=.d)

.PHONY: all debug clean

all: program

debug: program_debug

program: $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^

program_debug: $(DEBUG_OBJS)
	$(CXX) $(CXXFLAGS) -DDEBUG -o $@ $^

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

%.debug.o: %.cpp
	$(CXX) $(CXXFLAGS) -DDEBUG -c $< -o $@

clean:
	rm -f program program_debug $(OBJS) $(DEBUG_OBJS) $(DEPS)

-include $(DEPS)