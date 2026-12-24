# Builds ___name___. FBIde runs this for Build and Clean. By hand:
#
#   make                    build
#   make TARGET=Release     build the version for release
#   make clean              delete what was built
#
# Add FBC=<path> to use another compiler. FBIde sets both, and looks for the library in
# bin/<target>. The lines below a rule must start with a tab, not with spaces.

NAME    = ___name___
TARGET  = Debug
FBC     = fbc

# Make can't cope with spaces in the names of these.
SOURCES = $(wildcard src/*.bas)
HEADERS = $(wildcard inc/*.bi)

ifeq ($(TARGET),Release)
  FLAGS = -O 2
else
  FLAGS = -g -exx
endif

# Windows has other commands for files. Without SHELL, make would use sh when it finds one.
ifeq ($(OS),Windows_NT)
  SHELL  = cmd.exe
  OUTPUT = $(NAME).dll
  mkdir  = if not exist "$(subst /,\,$1)" mkdir "$(subst /,\,$1)"
  rmdir  = if exist "$(subst /,\,$1)" rmdir /s /q "$(subst /,\,$1)"
else
  OUTPUT = lib$(NAME)$(if $(filter Darwin,$(shell uname)),.dylib,.so)
  mkdir  = mkdir -p "$1"
  rmdir  = rm -rf "$1"
endif

# To make, a space without \ is the end of a name.
empty  =
escape = $(subst $(empty) ,\ ,$1)
FOLDER = bin/$(TARGET)

.PHONY: all clean

all: $(call escape,$(FOLDER)/$(OUTPUT))

# Everything is compiled again when a file has changed.
$(call escape,$(FOLDER)/$(OUTPUT)): $(SOURCES) $(HEADERS) Makefile
	$(call mkdir,$(FOLDER))
	$(FBC) $(FLAGS) -dll -i inc $(SOURCES) -x "$@"

clean:
	$(call rmdir,$(FOLDER))
