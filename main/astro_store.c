/* astro_store.c - see astro_store.h. */

#include "astro_store.h"

#include <stdio.h>

#include "crash_log.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "astro_store";

/* Shares the small littlefs partition that the crash log mounts at boot. */
#define STORE_PATH   CRASH_LOG_MOUNT_POINT "/astro.bin"
#define STORE_MAGIC  0x41535432u            /* "AST2": change with the layout */
#define STORE_STACK  6144

typedef struct {
    uint32_t magic;
    uint32_t size;
} header_t;

typedef struct {
    astro_saved_t    *data;
    bool              write;
    bool              ok;
    SemaphoreHandle_t done;
} job_t;

static bool read_file(astro_saved_t *data)
{
    FILE *f = fopen(STORE_PATH, "rb");
    if (!f) {
        return false;
    }
    header_t h;
    const bool ok = fread(&h, sizeof(h), 1, f) == 1 &&
                    h.magic == STORE_MAGIC && h.size == sizeof(*data) &&
                    fread(data, sizeof(*data), 1, f) == 1 &&
                    data->forecast.count >= 0 && data->forecast.count <= ASTRO_MAX_HOURS;
    fclose(f);
    return ok;
}

static bool write_file(const astro_saved_t *data)
{
    /* littlefs commits on close, so a power cut leaves the old file. */
    FILE *f = fopen(STORE_PATH, "wb");
    if (!f) {
        return false;
    }
    const header_t h = { STORE_MAGIC, sizeof(*data) };
    const bool ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(data, sizeof(*data), 1, f) == 1;
    return fclose(f) == 0 && ok;
}

static void store_task(void *arg)
{
    job_t *job = arg;
    job->ok = job->write ? write_file(job->data) : read_file(job->data);
    xSemaphoreGive(job->done);
    vTaskDelete(NULL);
}

static bool run_job(astro_saved_t *data, bool write)
{
    /* Flash access runs with the cache off, so this stack MUST be internal RAM,
     * which is what plain xTaskCreate gives. Do not make it a PSRAM stack. The
     * job lives in static memory for the same reason. */
    static job_t job;
    if (!job.done) {
        job.done = xSemaphoreCreateBinary();
        if (!job.done) {
            return false;
        }
    }
    job.data = data;
    job.write = write;
    job.ok = false;
    if (xTaskCreate(store_task, "astro_store", STORE_STACK, &job, 3, NULL) != pdPASS) {
        return false;
    }
    xSemaphoreTake(job.done, portMAX_DELAY);
    return job.ok;
}

bool astro_store_load(astro_saved_t *out)
{
    return run_job(out, false);
}

void astro_store_save(const astro_saved_t *in)
{
    if (!run_job((astro_saved_t *)in, true)) {
        ESP_LOGW(TAG, "Could not save the forecast");
    }
}
