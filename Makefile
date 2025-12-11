.PHONY: all, clean ,create

TARGET= app

CROSSCOMPILE =
PROJECT_DIR  = $(PWD)
OBJSDIR=  $(PROJECT_DIR)/build
CC   = 	  $(CROSSCOMPILE)gcc  
CXX  = 	  $(CROSSCOMPILE)g++ 

# add color
RED?= "\033[0;31;1m"
GREEN?= "\033[0;32;3m"
BLUE?= "\033[3;36m"
YELLOW?= "033[0;33;1m"
NONE?="\033[0m"
GOTOY?= "\033[%dC"

FFMPEG_FLAG = -lavformat -lavcodec -lavutil -lswresample -lswscale -lavfilter -lavdevice -lm -lpthread
CFLAGS += -Wall -g -pthread $(FFMPEG_FLAG)

include $(PROJECT_DIR)/source/Makefile.mk

LDFLAGS =

all: create $(OBJSDIR)/$(TARGET)

create:
	@mkdir -p $(OBJSDIR)

$(OBJSDIR)/$(TARGET) : $(OBJS)
	@echo ---------- BUILD PROJECT ----------
	@$(CC) $^ -o $@ $(CFLAGS) 
	@echo $(GREEN)"--Compiling executable file '$(OBJSDIR)/$(TARGET)'"$(NONE) $(BLUE)"OK"$(NONE)

$(OBJSDIR)/%.o:%.c $(HDRS)
	@$(CC) -c $< -o $@ $(CFLAGS) 
	@echo $(GREEN)"--Compiling '$<'--"$(NONE) $(BLUE)"OK"$(NONE)


$(OBJSDIR)/%.o:%.cpp $(HDRS)
	@$(CXX) -c $< -o $@ $(CFLAGS) 
	@echo $(GREEN)"--Compiling '$<'--"$(NONE) $(BLUE)"OK"$(NONE)


clean: 
	rm -rf $(OBJSDIR)
	@echo $(GREEN)"--Remove '$(OBJSDIR)'--"$(NONE) $(BLUE)"OK"$(NONE)
	@echo ""

	