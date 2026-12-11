CC      := gcc                                                                                                                                                                          
CFLAGS  := -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L -g -MMD -MP                                                                                                         
LDFLAGS :=                                                                                                                                                                              
																																														
TARGET  := node                                                                                                                                                                         
SRCS    := node.c network.c                                                                                                                                                             
OBJS    := $(SRCS:.c=.o)                                                                                                                                                                
DEPS    := $(OBJS:.o=.d)                                                                                                                                                                
																																														
.PHONY: all clean run                                                                                                                                                                   
																																														
all: $(TARGET)                                                                                                                                                                          
																																														
$(TARGET): $(OBJS)                                                                                                                                                                      
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)                                                                                                                                                   
																																														
%.o: %.c                                                                                                                                                                                
	$(CC) $(CFLAGS) -c -o $@ $<                                                                                                                                                           
																																														
run: $(TARGET)                                                                                                                                                                          
	./$(TARGET)                                                                                                                                                                           
																																														
clean:                                                                                                                                                                                  
	rm -f $(OBJS) $(DEPS) $(TARGET)                                                                                                                                                       
																																														
-include $(DEPS)       
