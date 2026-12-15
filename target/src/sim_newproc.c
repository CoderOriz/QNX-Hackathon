#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char *argv[]) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <new_name> <command> [args...]\n", argv[0]);
        return 1;
    }
    
    // argv[0] is the program name, argv[1] is new name, argv[2] is command
    char *new_name = argv[1];
    char *command = argv[2]; // file to exec (searched in PATH)
    char **new_argv = &argv[2];

    // Replace argv[0] with new name, but exec the real command file
    new_argv[0] = new_name;

    execvp(command, new_argv);
    perror("execvp");
    return 1;
}