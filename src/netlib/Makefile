CC = gcc
CXX = g++

lib2ndnet.a: client.o client_threads.o netsecure.o single.o single_threads.o zndNet.o udpio.o
	ar rcs ../$@ $^

client.o: client.cpp
	$(CXX) -fPIC -c -o $@ $<

client_threads.o: client_threads.cpp
	$(CXX) -fPIC -c -o $@ $<

netsecure.o: netsecure.cpp
	$(CXX) -fPIC -c -o $@ $<

single.o: single.cpp
	$(CXX) -fPIC -c -o $@ $<

single_threads.o: single_threads.cpp
	$(CXX) -fPIC -c -o $@ $<

zndNet.o: zndNet.cpp
	$(CXX) -fPIC -c -o $@ $<

udpio.o: udpio.cpp
	$(CXX) -fPIC -c -o $@ $<

clean:
	rm *.o

all: lib2ndnet.a
	