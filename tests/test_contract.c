/*
 * A chip model and a time model written against the contracts in C11, the
 * way a component writes them: operations, framing, a sample handed its
 * inputs, and a step after a pass.
 */
#include <stdio.h>

#include "looper_context.h"
#include "looper_device.h"
#include "looper_time_model_types.h"

/* From 1.0 on the major version is the contract's version; 0.x is still being shaped. */
_Static_assert(
    (LOOPER_CONTRACTS_MAJOR == 0) || (LOOPER_CONTRACT_ABI == LOOPER_CONTRACTS_MAJOR),
    "from 1.0 on the major version is LOOPER_CONTRACT_ABI"
);

typedef struct {
    uint8_t registers[4];
    double last_input;
    const looper_device_host_t *host;
} demo_chip_t;

static uint8_t demo_read(void *chip, uint16_t address)
{
    const demo_chip_t *self = chip;

    return (address < 4u) ? self->registers[address] : 0u;
}

/* A register is memory of the demo: counted before it is programmed, handed over when it changed (v0.11.0). */
static void demo_write(void *chip, uint16_t address, uint8_t value)
{
    demo_chip_t *self = chip;

    if (address >= 4u) {
        return;
    }
    if ((self->host != NULL) && (self->host->memory_programming != NULL)) {
        self->host->memory_programming(self->host->context, 1u, false);
    }
    self->registers[address] = value;
    if ((self->host != NULL) && (self->host->memory_changed != NULL)) {
        self->host->memory_changed(self->host->context, address, 1u);
    }
}

/* What a register holds, without what reading it does: the demo has no such effect. */
static uint8_t demo_peek(const void *chip, uint16_t address)
{
    const demo_chip_t *self = chip;

    return (address < 4u) ? self->registers[address] : 0u;
}

/* The power went: the demo notes the seed, as a flash would tear its page program by it. */
static void demo_power_cut(void *chip, uint64_t seed)
{
    ((demo_chip_t *)chip)->last_input = (double)seed;
}

/* What outlives the power: the demo keeps its registers, in pieces as small as asked. */
static size_t demo_keep(const void *chip, size_t offset, uint8_t *bytes, size_t capacity)
{
    const demo_chip_t *self = chip;
    size_t count = 0u;

    while ((count < capacity) && (offset + count < sizeof(self->registers))) {
        bytes[count] = self->registers[offset + count];
        count++;
    }
    return count;
}

/* The last life's registers come back, unless they are of another size than the demo's. */
static void demo_restore(void *chip, size_t offset, const uint8_t *bytes, size_t length, size_t total)
{
    demo_chip_t *self = chip;

    if (total != sizeof(self->registers)) {
        return;
    }
    for (size_t index = 0u; (index < length) && (offset + index < total); index++) {
        self->registers[offset + index] = bytes[index];
    }
}

static uint64_t demo_interval_us(const void *chip)
{
    (void)chip;
    return 1000u;
}

static void demo_attached(void *chip, const looper_device_host_t *host)
{
    demo_chip_t *self = chip;

    self->host = host;
    host->set_line(host->context, 0u, true);
}

static bool demo_sample(void *chip, const double *inputs, size_t count)
{
    demo_chip_t *self = chip;
    const uint8_t element[1] = {(uint8_t)(inputs[0] * 10.0)};

    if (count < 1u) {
        return false;
    }
    self->last_input = inputs[0];
    (void)self->host->push(self->host->context, 0u, element, sizeof(element));
    self->host->set_line(self->host->context, 0u, false);
    return true;
}

/* A request on the transmit stream 1: the chip takes one element, as a DAC would. */
static void demo_requested(void *chip, uint8_t stream)
{
    demo_chip_t *self = chip;
    uint8_t element[1] = {0u};

    if ((stream == 1u) && self->host->pull(self->host->context, stream, element, sizeof(element))) {
        self->last_input = (double)element[0];
    }
}

/* A flash whose busy bit a timer clears, and a CS input it follows. */
static void demo_busy_over(void *chip, uint32_t timer)
{
    ((demo_chip_t *)chip)->last_input = (double)timer;
}

static void demo_input_changed(void *chip, uint8_t input, bool high)
{
    ((demo_chip_t *)chip)->last_input = high ? (double)input : -1.0;
}

static bool demo_flash_transfer(void *chip, const uint8_t *tx, uint8_t *rx, size_t length)
{
    (void)chip;
    if (length >= 2u && tx[0] == 0x05u) {
        rx[1] = 0x00u;
    }
    return true;
}

static const looper_spi_device_ops_t demo_flash = {demo_flash_transfer};

static const looper_device_ops_t demo_ops = {
    .register_read = demo_read,
    .register_write = demo_write,
    .interval_us = demo_interval_us,
    .sample = demo_sample,
    .attached = demo_attached,
    .requested = demo_requested,
    .input_changed = demo_input_changed,
    .register_peek = demo_peek,
    .power_cut = demo_power_cut,
    .memory_keep = demo_keep,
    .memory_restore = demo_restore,
};

/* A host as a test plays it: it keeps the last line level and the last element. */
typedef struct {
    bool line;
    uint8_t element;
    size_t programmed;
    size_t changed_at;
} demo_host_state_t;

static void host_set_line(void *context, uint8_t line, bool high)
{
    (void)line;
    ((demo_host_state_t *)context)->line = high;
}

static bool host_push(void *context, uint8_t stream, const uint8_t *element, size_t width)
{
    (void)stream;
    ((demo_host_state_t *)context)->element = (width > 0u) ? element[0] : 0u;
    return true;
}

static bool host_pull(void *context, uint8_t stream, uint8_t *element, size_t width)
{
    (void)context;
    if ((stream != 1u) || (width == 0u)) {
        return false;
    }
    element[0] = 42u;
    return true;
}

/* A host that runs a timer at once: enough to see the chip's callback and its number. */
static uint32_t host_schedule(void *context, uint64_t after_us, void (*due)(void *chip, uint32_t timer), void *chip)
{
    (void)context;
    (void)after_us;
    due(chip, 7u);
    return 7u;
}

static uint64_t host_now_us(void *context)
{
    (void)context;
    return 0u;
}

static const looper_spi_frame_t demo_spi_frame = {
    .read_mask = 0x80u, .read_value = 0x80u, .address_mask = 0x7Fu,
    .header_length = 1u, .auto_increment = true,
};

static const looper_i2c_frame_t demo_i2c_frame = {.pointer_length = 1u, .auto_increment = true};

/* A BME280 writes pointer and data in pairs on both buses (v0.10.0). */
static const looper_i2c_frame_t demo_paired_i2c_frame = {.pointer_length = 1u, .auto_increment = true, .paired_writes = true};
static const looper_spi_frame_t demo_paired_spi_frame = {
    .read_mask = 0x80u, .read_value = 0x80u, .address_mask = 0x7Fu,
    .header_length = 1u, .auto_increment = true, .paired_writes = true,
};

/* The analog input a chip reads at the end of its own conversion (v0.10.0). */
static double host_read_input(void *context, uint8_t input)
{
    (void)context;
    return 20.0 + (double)input;
}

/* What a chip with memory tells of it (v0.11.0): the bytes it programs, and which are new. */
static void host_memory_programming(void *context, size_t length, bool erase)
{
    ((demo_host_state_t *)context)->programmed += erase ? 0u : length;
}

static void host_memory_changed(void *context, size_t offset, size_t length)
{
    (void)length;
    ((demo_host_state_t *)context)->changed_at = offset;
}

/* The memory of a chip is counted and handed over by a host that has both, and kept by one that has neither. */
static int memory_failures(void)
{
    demo_host_state_t state = {false, 0u, 0u, 0u};
    const looper_device_host_t host = {
        .context = &state, .set_line = host_set_line,
        .memory_programming = host_memory_programming, .memory_changed = host_memory_changed,
    };
    const looper_device_host_t older = {.context = &state, .set_line = host_set_line};
    demo_chip_t chip = {{0u}, 0.0, NULL};
    int failures = 0;

    demo_ops.attached(&chip, &host);
    demo_ops.register_write(&chip, 3u, 0x11u);
    failures += (state.programmed == 1u) && (state.changed_at == 3u) ? 0 : 1;
    demo_ops.attached(&chip, &older);
    demo_ops.register_write(&chip, 1u, 0x22u);
    failures += (state.programmed == 1u) && (state.changed_at == 3u) ? 0 : 1;
    failures += (demo_ops.register_read(&chip, 1u) == 0x22u) ? 0 : 1;
    return failures;
}

static uint64_t demo_step_us;

static const looper_time_param_spec_t demo_parameters[1] = {
    {.name = "step_us", .description = "The step after a pass without an effect.",
     .default_value = 100u, .minimum = 1u, .maximum = LOOPER_TIME_STEP_LIMIT_MICROSECONDS},
};

static void demo_begin(const looper_time_params_t *params)
{
    demo_step_us = (params->count > 0u) ? params->values[0] : 100u;
}

static uint64_t demo_after_pass(const looper_pass_facts_t *pass)
{
    return pass->had_effect ? 1000u : demo_step_us * 1000u;
}

static const looper_time_model_t demo_time_model = {
    .abi_version = LOOPER_CONTRACT_ABI,
    .name = "demo",
    .description = "1 us after an effect, step_us otherwise.",
    .parameters = demo_parameters,
    .parameter_count = 1u,
    .begin = demo_begin,
    .after_pass = demo_after_pass,
    .time_read_cost = NULL,
};

static int time_model_failures(void)
{
    const uint64_t values[1] = {250u};
    const looper_time_params_t params = {.pass_us = 100u, .count = 1u, .values = values};
    const looper_pass_facts_t quiet = {.had_effect = false, .time_reads = 0u, .next_due_ns = LOOPER_TIME_NOTHING_DUE};
    const looper_pass_facts_t busy = {.had_effect = true, .time_reads = 3u, .next_due_ns = 5000u};
    int failures = 0;

    demo_time_model.begin(&params);
    failures += (demo_time_model.after_pass(&quiet) == 250000u) ? 0 : 1;
    failures += (demo_time_model.after_pass(&busy) == 1000u) ? 0 : 1;
    failures += (demo_time_model.parameter_count <= LOOPER_TIME_MODEL_PARAMETERS_MAX) ? 0 : 1;
    return failures;
}

/* A port of an RTOS of two tasks, written against looper_context.h, on a host that only counts. */
typedef struct {
    int switches;
    int masked;
    uint32_t last_reason;
    looper_context_t *running;
} demo_host_count_t;

static looper_context_t *demo_tasks[2] = {(looper_context_t *)&demo_tasks[0], (looper_context_t *)&demo_tasks[1]};

static looper_context_t *demo_create(void *context, void (*entry)(void *), void *argument, size_t stack_bytes, const char *name)
{
    (void)context, (void)entry, (void)argument, (void)stack_bytes, (void)name;
    return demo_tasks[0];
}

static looper_context_t *demo_current(void *context)
{
    return ((demo_host_count_t *)context)->running;
}

static void demo_switch_to(void *context, looper_context_t *next, uint32_t reason)
{
    demo_host_count_t *host = context;

    host->switches++;
    host->last_reason = reason;
    host->running = next;
}

static void demo_critical(void *context, bool enter)
{
    ((demo_host_count_t *)context)->masked += enter ? 1 : -1;
}

static bool demo_in_isr(void *context)
{
    (void)context;
    return false;
}

static const looper_rtos_host_t *demo_rtos_host;

/* Round robin of the two: forced or not, the other one runs. */
static void demo_may_switch(void *port, bool forced)
{
    looper_context_t *now = demo_rtos_host->current(demo_rtos_host->context);

    (void)port;
    demo_rtos_host->switch_to(
        demo_rtos_host->context, now == demo_tasks[0] ? demo_tasks[1] : demo_tasks[0],
        forced ? (uint32_t)LOOPER_SWITCH_RACE : (uint32_t)LOOPER_SWITCH_TICK
    );
}

/* Both tasks, the running one first. */
static size_t demo_list_tasks(void *port, looper_rtos_task_t *into, size_t capacity)
{
    size_t count = 0u;

    (void)port;
    for (size_t index = 0u; index < 2u && count < capacity; index++) {
        const bool running = demo_rtos_host->current(demo_rtos_host->context) == demo_tasks[index];
        const looper_rtos_task_t task = {
            demo_tasks[index], index == 0u ? "first" : "second",
            running ? (uint32_t)LOOPER_TASK_RUNNING : (uint32_t)LOOPER_TASK_READY, 1u, 128u, 0u,
        };
        into[count++] = task;
    }
    return count;
}

static int check_rtos_port(void)
{
    demo_host_count_t count = {0, 0, 0u, NULL};
    const looper_rtos_host_t host = {
        .context = &count, .create = demo_create, .current = demo_current, .switch_to = demo_switch_to,
        .critical = demo_critical, .in_isr = demo_in_isr,
    };
    const looper_rtos_port_t port = {.port = NULL, .may_switch = demo_may_switch, .tasks = demo_list_tasks};
    looper_rtos_task_t listed[2];
    int failures = 0;

    demo_rtos_host = &host;
    count.running = host.create(host.context, NULL, NULL, 1024u, "first");
    host.critical(host.context, true);
    host.critical(host.context, false);
    port.may_switch(port.port, false);
    port.may_switch(port.port, true);
    failures += (count.switches == 2 && count.running == demo_tasks[0] && count.masked == 0) ? 0 : 1;
    failures += count.last_reason == (uint32_t)LOOPER_SWITCH_RACE ? 0 : 1;
    failures += port.tasks(port.port, listed, 2u) == 2u && listed[0].state == (uint32_t)LOOPER_TASK_RUNNING ? 0 : 1;
    failures += host.in_isr(host.context) ? 1 : 0;
    return failures;
}

int main(void)
{
    demo_chip_t chip = {{0u}, 0.0, NULL};
    const double inputs[1] = {2.5};
    demo_host_state_t state = {false, 0u, 0u, 0u};
    const looper_device_host_t host = {.context = &state, .set_line = host_set_line, .push = host_push, .now_us = host_now_us, .pull = host_pull, .schedule = host_schedule, .read_input = host_read_input};
    int failures = check_rtos_port();

    demo_ops.attached(&chip, &host);
    failures += state.line ? 0 : 1;

    demo_ops.register_write(&chip, 2u, 0x5Au);
    failures += (demo_ops.register_read(&chip, 2u) == 0x5Au) ? 0 : 1;
    failures += (demo_ops.register_peek(&chip, 2u) == 0x5Au) ? 0 : 1;
    failures += (demo_ops.interval_us(&chip) == 1000u) ? 0 : 1;
    failures += demo_ops.sample(&chip, inputs, 1u) ? 0 : 1;
    failures += (chip.last_input == 2.5) ? 0 : 1;
    failures += (!state.line && state.element == 25u) ? 0 : 1;
    failures += (demo_spi_frame.header_length == 1u) && (demo_i2c_frame.pointer_length == 1u) ? 0 : 1;
    failures += (LOOPER_DEVICE_INPUT_CAPACITY >= 1u) ? 0 : 1;
    failures += demo_paired_i2c_frame.paired_writes && demo_paired_spi_frame.paired_writes && !demo_i2c_frame.paired_writes ? 0 : 1;
    failures += (chip.host->read_input(chip.host->context, 1u) == 21.0) ? 0 : 1;
    demo_ops.requested(&chip, 1u);
    failures += (chip.last_input == 42.0) ? 0 : 1;
    (void)host.schedule(host.context, 3000u, demo_busy_over, &chip);
    failures += (chip.last_input == 7.0) ? 0 : 1;
    demo_ops.input_changed(&chip, 2u, true);
    failures += (chip.last_input == 2.0) ? 0 : 1;
    demo_ops.power_cut(&chip, 9u);
    failures += (chip.last_input == 9.0) ? 0 : 1;
    {
        /* Kept in pieces of three, restored into a chip of the next life, refused at another size. */
        demo_chip_t next = {0};
        uint8_t kept[8] = {0};
        size_t taken = 0u;
        size_t piece;

        while ((piece = demo_ops.memory_keep(&chip, taken, &kept[taken], 3u)) != 0u) {
            taken += piece;
        }
        failures += (taken == 4u) && (kept[2] == 0x5Au) ? 0 : 1;
        demo_ops.memory_restore(&next, 0u, kept, 3u, taken);
        demo_ops.memory_restore(&next, 3u, &kept[3], 1u, taken);
        failures += (next.registers[2] == 0x5Au) ? 0 : 1;
        demo_ops.memory_restore(&next, 0u, (const uint8_t[2]){0u, 0u}, 2u, 2u);
        failures += (next.registers[0] == chip.registers[0]) && (next.registers[2] == 0x5Au) ? 0 : 1;
        failures += (LOOPER_DEVICE_MEMORY_CAPACITY >= 16u * 1024u * 1024u) ? 0 : 1;
    }
    {
        const uint8_t status_read[2] = {0x05u, 0x00u};
        uint8_t answer[2] = {0xFFu, 0xFFu};
        const looper_device_can_frame_t frame = {.id = 0x123u, .length = 1u, .data = {0x42u}};

        failures += demo_flash.transfer(&chip, status_read, answer, 2u) && answer[1] == 0x00u ? 0 : 1;
        failures += (frame.length <= LOOPER_DEVICE_CAN_PAYLOAD_CAPACITY) ? 0 : 1;
    }
    failures += time_model_failures();
    failures += memory_failures();
    printf("contract_c: %d failed\n", failures);
    return (failures == 0) ? 0 : 1;
}
