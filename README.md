# myshell
A small Unix shell in C.

## Features
- Runs external commands
- Built-ins: cd, exit [0-255]
- Pipelines of up to 16 commands
- Redirection: < and >
- Operators work with or without spaces (ls|wc, sleep 5&)
- Background jobs with &, reaped at the next prompt
- Ctrl+C interrupts the foreground job, not the shell

## Limitations
- No quotes, escapes, variables, globbing, ; or >>
- cd and exit don't work with pipes, redirects or &
- No job control; Ctrl+Z and Ctrl+\ aren't handled
- Lines over 4095 characters are rejected

## Build
    gcc -Wall -Wextra myshell.c -o myshell