TARGET=server
CC=g++
INCLUDE_PATH=../include
INSTALL_PATH=/usr/bin/
LIBRARY_PATH=
LIBRARY=-lpthread -lmysqlclient
CPPFLAGS=-I$(INCLUDE_PATH) -c -pipe -g -std=gnu++11 -Wall -W -fPIC
RM=rm -rf
COPY=sudo cp

SFILE=$(wildcard *.cpp)
DFILE=$(patsubst %.cpp,%.o,$(SFILE))
HFILE=$(wildcard $(INCLUDE_PATH)/*.h)

.PHONY: clean output install

$(TARGET): $(DFILE)
	$(CC) $^ -o $@ $(LIBRARY)

%.o: %.cpp $(HFILE)
	$(CC) $(CPPFLAGS) $< -o $@

clean:
	$(RM) $(DFILE) $(TARGET)

output:
	@echo $(INSTALL_PATH)$(TARGET)

install:
	$(COPY) $(TARGET) $(INSTALL_PATH)
