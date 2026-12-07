/* termux-api.c - helper binary for calling termux api classes
 * Usage: termux-api ${API_METHOD} ${ADDITIONAL_FLAGS}
 * This executes
 *   am broadcast com.termux.api/.TermuxApiReceiver \
 *   --es socket_input ${INPUT_SOCKET} \
 *   --es socket_output ${OUTPUT_SOCKET} \
 *   --es api_method ${API_METHOD} \
 *   ${ADDITIONAL_FLAGS}
 * where ${INPUT_SOCKET} and ${OUTPUT_SOCKET} are addresses to linux
 * abstract namespace sockets, used to pass on stdin to the java
 * implementation and pass back output from java to stdout.
 *
 * Optional environment variables, for scripts that need them:
 *   TERMUX_API_TIMEOUT=seconds         exit with status 1 if Termux:API has
 *                                      not answered by then, instead of
 *                                      waiting forever (it cannot answer
 *                                      while not installed, or frozen or
 *                                      killed by Android)
 *   TERMUX_CALLBACK_FD_REQUIRED=true   exit with status 1 if no file
 *                                      descriptor was received, so a script
 *                                      that runs TERMUX_CALLBACK can tell
 *                                      that the callback did not run
 */

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "termux-api.h"

#define MAX_TIMEOUT_SECONDS 86400

static char timeout_message[160];
static size_t timeout_message_length;
static bool timeout_armed;

static void on_timeout(int signal_number) {
    (void) signal_number;
    /* Only async-signal-safe calls here. */
    ssize_t written = write(STDERR_FILENO, timeout_message, timeout_message_length);
    (void) written;
    _exit(1);
}

static bool is_true(const char *name) {
    const char *value = getenv(name);
    return value != NULL && strcmp(value, "true") == 0;
}

/* Arm the TERMUX_API_TIMEOUT alarm, if it is set. */
static void arm_timeout(void) {
    const char *value = getenv("TERMUX_API_TIMEOUT");
    if (value == NULL || value[0] == '\0') return;

    char *end;
    errno = 0;
    unsigned long seconds = strtoul(value, &end, 10);
    if (errno != 0 || end == value || *end != '\0' || value[0] == '-' ||
        seconds == 0 || seconds > MAX_TIMEOUT_SECONDS) {
        fprintf(stderr, "Invalid TERMUX_API_TIMEOUT \"%s\", expected 1-%d seconds\n",
                value, MAX_TIMEOUT_SECONDS);
        exit(1);
    }

    int length = snprintf(timeout_message, sizeof(timeout_message),
                          "No answer from Termux:API within %lu seconds; check that it is"
                          " installed and allowed to run in the background\n", seconds);
    timeout_message_length = length > 0 ? (size_t) length : 0;

    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = on_timeout;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGALRM, &action, NULL) == -1) {
        perror("sigaction");
        exit(1);
    }
    alarm((unsigned int) seconds);
    timeout_armed = true;
}

int main(int argc, char** argv) {
    arm_timeout();

    /* Run the api command */
    int fd = run_api_command(argc, argv);

    /* Our alarm would survive exec and kill the callback. Only cancel our own: an
       alarm the caller left pending is not ours to change. */
    if (timeout_armed) alarm(0);

    if (fd != -1) { exec_callback(fd); }

    if (is_true("TERMUX_CALLBACK_FD_REQUIRED")) {
        fprintf(stderr, "No file descriptor was received from Termux:API\n");
        return 1;
    }

    return 0;
}
