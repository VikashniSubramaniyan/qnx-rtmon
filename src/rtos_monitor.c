/*
 * QNX-RTMON: real-time monitoring, fault detection and recovery.
 *
 * Three POSIX threads share the system state:
 *   worker  - increments a heartbeat cycle counter every second
 *   monitor - samples values every 2 s, detects faults, reports recovery
 *   http    - serves the state as JSON and accepts fault injection requests
 */
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define PORT 8080
#define CPU_LIMIT 85.0
#define TEMP_LIMIT 75.0
#define MEM_LIMIT 90.0
#define MONITOR_PERIOD_S 2
#define WORKER_PERIOD_S 1

typedef struct {
    double cpu, temp, mem;
    char status[16];
    char fault[64];
    char recovery[96];
    char updated[32];
    unsigned long cycle, faults, recoveries;
} SystemState;

static SystemState state;
static pthread_mutex_t state_mutex = PTHREAD_MUTEX_INITIALIZER;

/* Pending fault injection request, "none" when empty */
static char injected[24] = "none";
static pthread_mutex_t inject_mutex = PTHREAD_MUTEX_INITIALIZER;

static volatile int running = 1;

static void timestamp(char *buf, size_t len)
{
    time_t now = time(NULL);
    struct tm *local = localtime(&now);

    if (local)
        strftime(buf, len, "%Y-%m-%d %H:%M:%S", local);
}

static void *worker_thread(void *arg)
{
    (void)arg;

    while (running) {
        pthread_mutex_lock(&state_mutex);
        state.cycle++;
        pthread_mutex_unlock(&state_mutex);
        sleep(WORKER_PERIOD_S);
    }
    return NULL;
}

static const char *recovery_for(const char *fault)
{
    if (!strcmp(fault, "HIGH_CPU_USAGE"))
        return "Non-critical workload throttled (demo)";
    if (!strcmp(fault, "HIGH_TEMPERATURE"))
        return "Thermal protection action requested (demo)";
    if (!strcmp(fault, "HIGH_MEMORY_USAGE"))
        return "Memory service recovery requested (demo)";
    return "Worker restart requested (demo)";
}

static void *monitor_thread(void *arg)
{
    unsigned long sample = 0;
    (void)arg;

    while (running) {
        char request[24];
        char fault[64] = "None";
        char recovery[96] = "Standby";

        /* Simulated readings that stay within normal limits */
        double cpu = 48 + (sample * 7) % 30;
        double temp = 50 + (sample * 3) % 20;
        double mem = 56 + (sample * 5) % 25;
        sample++;

        /* Take and clear any pending injection */
        pthread_mutex_lock(&inject_mutex);
        strcpy(request, injected);
        strcpy(injected, "none");
        pthread_mutex_unlock(&inject_mutex);

        if (!strcmp(request, "cpu"))
            cpu = 96;
        else if (!strcmp(request, "temperature"))
            temp = 88;
        else if (!strcmp(request, "memory"))
            mem = 97;
        else if (!strcmp(request, "heartbeat"))
            strcpy(fault, "WORKER_HEARTBEAT_LOST");

        /* Classify: the first threshold crossed wins */
        if (!strcmp(fault, "None")) {
            if (cpu > CPU_LIMIT)
                strcpy(fault, "HIGH_CPU_USAGE");
            else if (temp > TEMP_LIMIT)
                strcpy(fault, "HIGH_TEMPERATURE");
            else if (mem > MEM_LIMIT)
                strcpy(fault, "HIGH_MEMORY_USAGE");
        }

        int faulty = strcmp(fault, "None") != 0;
        if (faulty) {
            strcpy(recovery, recovery_for(fault));
            printf("[RECOVERY] %s\n", recovery);
        }

        pthread_mutex_lock(&state_mutex);
        state.cpu = cpu;
        state.temp = temp;
        state.mem = mem;
        strcpy(state.status, faulty ? "FAULT" : "NORMAL");
        strcpy(state.fault, fault);
        strcpy(state.recovery, recovery);
        if (faulty) {
            state.faults++;
            state.recoveries++;
        }
        timestamp(state.updated, sizeof(state.updated));
        pthread_mutex_unlock(&state_mutex);

        printf("[MONITOR] CPU %.1f%% TEMP %.1fC MEM %.1f%% %s %s\n",
               cpu, temp, mem, faulty ? "FAULT" : "NORMAL", fault);
        sleep(MONITOR_PERIOD_S);
    }
    return NULL;
}

static void state_to_json(char *buf, size_t len)
{
    SystemState copy;

    /* Copy under the lock, format outside it */
    pthread_mutex_lock(&state_mutex);
    copy = state;
    pthread_mutex_unlock(&state_mutex);

    snprintf(buf, len,
             "{\"cpu\":%.1f,\"temperature\":%.1f,\"memory\":%.1f,"
             "\"status\":\"%s\",\"fault\":\"%s\",\"recovery\":\"%s\","
             "\"cycle\":%lu,\"faults_detected\":%lu,\"recoveries\":%lu,"
             "\"last_update\":\"%s\"}",
             copy.cpu, copy.temp, copy.mem,
             copy.status, copy.fault, copy.recovery,
             copy.cycle, copy.faults, copy.recoveries,
             copy.updated);
}

static void send_json(int client, const char *body)
{
    char header[512];

    snprintf(header, sizeof(header),
             "HTTP/1.1 200 OK\r\n"
             "Content-Type: application/json\r\n"
             "Access-Control-Allow-Origin: *\r\n"
             "Cache-Control: no-store\r\n"
             "Connection: close\r\n"
             "Content-Length: %lu\r\n\r\n",
             (unsigned long)strlen(body));
    write(client, header, strlen(header));
    write(client, body, strlen(body));
}

/* Handles GET /inject?type=<name>; unknown names are ignored */
static void handle_inject(const char *req)
{
    const char *query = strstr(req, "type=") + 5;
    char type[24] = {0};

    for (int i = 0; query[i] && query[i] != ' ' && query[i] != '&' && i < 22; i++)
        type[i] = query[i];

    if (!strcmp(type, "cpu") || !strcmp(type, "temperature") ||
        !strcmp(type, "memory") || !strcmp(type, "heartbeat")) {
        pthread_mutex_lock(&inject_mutex);
        strcpy(injected, type);
        pthread_mutex_unlock(&inject_mutex);
    }
}

static void *http_thread(void *arg)
{
    (void)arg;

    int server = socket(AF_INET, SOCK_STREAM, 0);
    int reuse = 1;
    struct sockaddr_in addr;

    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(PORT);

    if (bind(server, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        return NULL;
    }
    if (listen(server, 8) < 0) {
        perror("listen");
        return NULL;
    }
    printf("[HTTP] Listening on port %d\n", PORT);

    while (running) {
        int client = accept(server, NULL, NULL);
        if (client < 0)
            continue;

        char req[1024] = {0};
        char body[1200];
        int n = read(client, req, sizeof(req) - 1);

        if (n > 0 && strstr(req, "GET /inject?type=") == req) {
            handle_inject(req);
            strcpy(body, "{\"accepted\":true}");
        } else if (n > 0 && strstr(req, "GET /status") == req) {
            state_to_json(body, sizeof(body));
        } else {
            strcpy(body, "{\"error\":\"Use /status or "
                         "/inject?type=cpu|temperature|memory|heartbeat\"}");
        }
        send_json(client, body);
        close(client);
    }

    close(server);
    return NULL;
}

int main(void)
{
    pthread_t worker, monitor, http;

    memset(&state, 0, sizeof(state));
    strcpy(state.status, "STARTING");
    strcpy(state.fault, "None");
    strcpy(state.recovery, "Standby");

    puts("QNX Real-Time Monitoring / Fault Detection / Recovery");

    if (pthread_create(&worker, NULL, worker_thread, NULL) ||
        pthread_create(&monitor, NULL, monitor_thread, NULL) ||
        pthread_create(&http, NULL, http_thread, NULL)) {
        perror("pthread_create");
        return 1;
    }
    puts("Threads started. Dashboard: http://<QNX-IP>:8080/status");

    pthread_join(http, NULL);
    running = 0;
    pthread_join(monitor, NULL);
    pthread_join(worker, NULL);
    return 0;
}
