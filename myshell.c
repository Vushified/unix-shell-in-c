#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <stdlib.h>
#include <ctype.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <signal.h>

void on_init(int sig)
{
    (void)sig;
    static const char msg[] = "\nCaught SIGINT! press Ctrl+D to quit.\n";
    write(STDOUT_FILENO, msg, sizeof(msg) - 1);
}

struct command
{
    char *argv[64];
    char *infile;
    char *outfile;
};
struct pipeline
{
    struct command cmds[16];
    int count;
    int background;
};

static int is_operator(char c)
{
    return (c == '|' || c == '>' || c == '<' || c == '&');
}

int tokenize(const char *line, char *out, char **arr)
{
    int count = 0;
    int in_word = 0;
    const char *read_ptr = line;
    char *write_ptr = out;

    while (*read_ptr != '\0')
    {
        char ch = *read_ptr;

        if (isspace((unsigned char)ch))
        {
            if (in_word)
            {
                *write_ptr++ = '\0';
                in_word = 0;
            }
        }
        else if (is_operator(ch))
        {
            if (in_word)
            {
                *write_ptr++ = '\0';
                in_word = 0;
            }
            arr[count++] = write_ptr;
            *write_ptr++ = ch;
            *write_ptr++ = '\0';
        }
        else
        {
            if (!in_word)
            {
                arr[count++] = write_ptr;
                in_word = 1;
            }
            *write_ptr++ = ch;
        }

        read_ptr++;
    }

    if (in_word)
    {
        *write_ptr++ = '\0';
    }

    arr[count] = NULL;
    return count;
}

static int is_op(const char *s)
{
    return !strcmp(s, "|") || !strcmp(s, "<") || !strcmp(s, ">") || !strcmp(s, "&");
}

static int fail(const char *msg)
{
    fprintf(stderr, "syntax error: %s\n", msg);
    return -1;
}

int parse(char **arr, struct pipeline *p)
{
    int cr = 0;
    p->count = 0;
    p->background = 0;

    while (1)
    {
        if (p->count >= 16)
            return fail("too many commands");

        struct command *c = &p->cmds[p->count];
        c->infile = NULL;
        c->outfile = NULL;
        int j = 0;

        while (arr[cr] != NULL && strcmp(arr[cr], "|") != 0)
        {
            if (!strcmp(arr[cr], "<") || !strcmp(arr[cr], ">"))
            {
                if (arr[cr + 1] == NULL || is_op(arr[cr + 1]))
                    return fail("missing filename");
                if (arr[cr][0] == '<')
                    c->infile = arr[cr + 1];
                else
                    c->outfile = arr[cr + 1];
                cr += 2;
            }
            else if (!strcmp(arr[cr], "&"))
            {
                if (arr[cr + 1] != NULL)
                    return fail("& must be at the end");
                p->background = 1;
                cr++;
            }
            else
            {
                if (j >= 63)
                    return fail("too many arguments");
                c->argv[j++] = arr[cr++];
            }
        }

        if (j == 0)
            return fail("missing command");
        c->argv[j] = NULL;
        p->count++;

        if (arr[cr] == NULL)
            return 0;
        cr++; // step over "|"
    }
}

int main(void)
{
    int buff_size = 4096;
    char buff[buff_size];
    char out[2 * buff_size];
    char *arr[buff_size];
    char *point = buff;
    char *last = &buff[buff_size - 1];
    char *end;
    int c;

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_init;
    sa.sa_flags = 0;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);

    while (1)
    {
        while (waitpid(-1, NULL, WNOHANG) > 0)
        {
            write(1, "reaped one\n", 11);
        }

        point = buff;
        printf("vids@vhistle:");
        fflush(stdout);

        errno = 0;
        c = getchar();

        if (c == EOF)
        {
            if (errno == EINTR)
            {
                clearerr(stdin);
                continue;
            }
            break;
        }

        while (c != '\n' && point < last && c != EOF)
        {
            *point = c;
            point++;
            c = getchar();
        }
        *point = '\0';

        // reject the whole line if something other than blanks did not fit
        int no_pro = 0;
        while (c == ' ' || c == '\t')
            c = getchar();
        if (c != '\n' && c != EOF)
            no_pro = 1;
        while (c != '\n' && c != EOF)
            c = getchar();
        if (no_pro == 1)
        {
            fprintf(stderr, "line too long to be processed\n");
            continue;
        }

        tokenize(buff, out, arr);
        if (arr[0] == NULL)
            continue;

        if (!strcmp(arr[0], "cd"))
        {
            char *dir = arr[1] != NULL ? arr[1] : getenv("HOME");
            if (dir == NULL)
                fprintf(stderr, "home directory not set\n");
            else if (chdir(dir) == -1)
                perror("chdir");
            continue;
        }

        if (!strcmp(arr[0], "exit"))
        {
            if (arr[1] == NULL)
                exit(0);
            long n = strtol(arr[1], &end, 10);
            if (end == arr[1] || *end != '\0' || n > 255 || n < 0)
                fprintf(stderr, "no such exit status: %s\n", arr[1]);
            else
                exit(n);
            continue;
        }

        struct pipeline p;
        if (parse(arr, &p) == -1)
            continue;

        int prev_read = -1;
        int i = 0;
        int last = p.count - 1;
        int id[16];
        int id_c = 0;
        pid_t pgid = 0; // one group for a background pipeline

        while (i <= last)
        {
            int f[2];
            if (i != last && pipe(f) == -1)
            {
                perror("pipe");
                break;
            }

            fflush(stdout);
            int ch1 = fork();
            if (ch1 == -1)
            {
                perror("fork");
                if (i != last)
                {
                    close(f[0]);
                    close(f[1]);
                }
                break;
            }

            if (ch1 == 0)
            {
                sa.sa_handler = SIG_DFL;
                sigaction(SIGINT, &sa, NULL);
                if (p.background == 1)
                    setpgid(0, pgid);

                if (prev_read != -1)
                {
                    if (dup2(prev_read, STDIN_FILENO) == -1)
                    {
                        perror("dup2");
                        _exit(1);
                    }
                    close(prev_read);
                }
                if (i != last)
                {
                    close(f[0]);
                    if (dup2(f[1], STDOUT_FILENO) == -1)
                    {
                        perror("dup2");
                        _exit(1);
                    }
                    close(f[1]);
                }

                if (p.cmds[i].infile != NULL)
                {
                    int fd = open(p.cmds[i].infile, O_RDONLY);
                    if (fd == -1)
                    {
                        perror(p.cmds[i].infile);
                        _exit(1);
                    }
                    if (dup2(fd, STDIN_FILENO) == -1)
                    {
                        perror("dup2");
                        _exit(1);
                    }
                    close(fd);
                }

                if (p.cmds[i].outfile != NULL)
                {
                    int fd2 = open(p.cmds[i].outfile, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                    if (fd2 == -1)
                    {
                        perror(p.cmds[i].outfile);
                        _exit(1);
                    }
                    if (dup2(fd2, STDOUT_FILENO) == -1)
                    {
                        perror("dup2");
                        _exit(1);
                    }
                    close(fd2);
                }

                execvp(p.cmds[i].argv[0], p.cmds[i].argv);
                perror(p.cmds[i].argv[0]);
                _exit(127);
            }

            if (p.background == 1)
            {
                setpgid(ch1, pgid); // also set here, to avoid a race
                if (pgid == 0)
                    pgid = ch1;
            }
            id[id_c++] = ch1;

            if (prev_read != -1)
            {
                close(prev_read);
                prev_read = -1;
            }
            if (i != last)
            {
                close(f[1]);
                prev_read = f[0]; // keep open for the next child
            }
            i++;
        }

        if (prev_read != -1) // only if we broke out early
            close(prev_read);

        if (p.background == 0)
        {
            int id_ch = 0;
            int statusr;
            while (id_ch < id_c)
            {
                pid_t r;
                do
                {
                    r = waitpid(id[id_ch], &statusr, 0);
                } while (r == -1 && errno == EINTR);

                if (r == -1)
                    perror("waitpid");
                else if (id_ch == last && WIFEXITED(statusr))
                    printf("child exit code: %d\n", WEXITSTATUS(statusr));
                else if (id_ch == last && WIFSIGNALED(statusr))
                    printf("child killed by signal: %d\n", WTERMSIG(statusr));

                id_ch++;
            }
        }
    }
    return 0;
}