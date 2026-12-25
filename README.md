# looper-rt-contracts

The contracts between the looper runtime and the models it runs -- chip
models and time models -- as C headers and nothing else.

A chip model is the device and nothing around it: a register file, what
reading or writing a register does, and -- for a converter -- how often it
samples and what a sample makes of its inputs. How the firmware reaches the
registers over SPI or I2C, when a sample is taken and where its inputs come
from is the runtime's part. The runtime binds any model that implements this
contract; a component repository therefore needs no glue code of its own.

A time model decides how far simulated time moves after a pass of the
firmware's loop and what a reading of the microsecond clock costs. It is pure
arithmetic over what the runtime tells it.

The headers declare no function and no object. A component builds and is
tested against them alone, without the runtime.

## What is in it

`include/looper_contract.h`: `LOOPER_CONTRACT_ABI`, the version of all of
them.

`include/looper_device.h`, a chip model:

- `looper_device_ops_t` -- read and write a register (with whatever the chip
  does on a read, such as a status register that clears), the interval
  between samples, taking a sample of the inputs handed in, and `attached`
  (v0.2.0), called with the host when the runtime binds the model, and
  `requested` (v0.3.0), called when the board's request paces a stream.
- `looper_spi_frame_t`, `looper_i2c_frame_t` -- how a part frames an access,
  as data a component ships beside its model.
- `looper_device_host_t` -- what the runtime hands a model when it binds it:
  `set_line` for an output line (INT, DRDY, ALERT), `push` for an element of
  a receiving DMA stream, `pull` (v0.3.0) for one of a transmitting stream,
  `now_us` for the simulated time. The model keeps it from
  `attached` and calls it when the chip acts; the board decides which pin a
  line drives and which DMA channel a stream fills. Lines and streams are
  numbered by the chip from zero (a chip has at most
  `LOOPER_DEVICE_LINE_CAPACITY`, 8, lines and `LOOPER_DEVICE_STREAM_CAPACITY`, 4,
  streams), and a line or stream the board did not wire goes nowhere. The model
  sets its lines to their reset levels in `attached`, because a pin wired later
  takes the level its line has then. `push` says whether anything took the
  element: it answers `false` when the stream is not wired, the channel does
  not run or its width differs.

`include/looper_time_model_types.h`, a time model:

- `looper_time_model_t` -- its name, its parameters, what it takes before the
  firmware starts, the step after a pass and the cost of a clock read.
- `looper_time_param_spec_t`, `looper_time_params_t`, `looper_pass_facts_t`
  and the limits the runtime holds every model to.

## Using it

```cmake
include(FetchContent)
FetchContent_Declare(looper_rt_contracts
    GIT_REPOSITORY https://github.com/donsprallo/looper-rt-contracts.git
    GIT_TAG        v0.11.0)
FetchContent_MakeAvailable(looper_rt_contracts)

target_link_libraries(my_chip PUBLIC looper::device)
```

A chip model then implements the operations:

```c
#include "looper_device.h"

_Static_assert(LOOPER_CONTRACT_ABI == 1u, "written against version 1 of the contract");

const looper_device_ops_t my_chip_ops = {
    .register_read = my_chip_read,
    .register_write = my_chip_write,
    .interval_us = my_chip_interval_us,
    .sample = my_chip_sample,
};

const looper_spi_frame_t MY_CHIP_FRAME = {
    .read_mask = 0x80u, .read_value = 0x80u, .address_mask = 0x7Fu,
    .header_length = 1u, .auto_increment = true,
};
```

A chip that acts by itself keeps the host it is given and calls it:

```c
static void my_chip_attached(void *chip, const looper_device_host_t *host)
{
    struct my_chip *self = chip;

    self->host = host;
    host->set_line(host->context, MY_CHIP_LINE_INT, true); /* active low: idle high */
}

static bool my_chip_sample(void *chip, const double *inputs, size_t count)
{
    struct my_chip *self = chip;
    const uint8_t element[2] = {self->counts & 0xFFu, self->counts >> 8u};

    /* ... convert inputs ... */
    self->host->push(self->host->context, MY_CHIP_STREAM_SAMPLES, element, sizeof(element));
    self->host->set_line(self->host->context, MY_CHIP_LINE_INT, false);
    return true;
}
```

A time model fills a `looper_time_model_t`:

```c
#include "looper_time_model_types.h"

static uint64_t my_after_pass(const looper_pass_facts_t *pass)
{
    return pass->had_effect ? 1000u : 100000u; /* 1 us after an effect, else 100 us */
}

const looper_time_model_t my_time_model = {
    .abi_version = LOOPER_CONTRACT_ABI,
    .name = "my_time",
    .description = "1 us after an effect, 100 us otherwise.",
    .after_pass = my_after_pass,
};
```

Offering it to a simulation is the runtime's part. The project registers it
in a file of its own, named under `time_models` in its `looper.toml`:

```c
#include "looper_time_model.h"

extern const looper_time_model_t my_time_model;
LOOPER_TIME_MODEL_REGISTER(my_time_model)
```

Give your own names your own prefix: `looper_` belongs to the runtime and the
components it ships.

## Versions

One number, `LOOPER_CONTRACT_ABI`, covers every header: models are compiled
from source with every build and come from one tag. The runtime refuses a
time model built against another number.

While the major version is 0 the contracts are still being shaped and may
change with any minor version. From 1.0 on, `LOOPER_CONTRACT_ABI` rises when
a member changes its meaning or its signature and the major version is that
number; adding something an existing model does not notice is a minor
version.

v0.2.0 adds `looper_device_host_t`, the member `attached` at the end of
`looper_device_ops_t`, `LOOPER_DEVICE_LINE_CAPACITY` and
`LOOPER_DEVICE_STREAM_CAPACITY`; `LOOPER_CONTRACT_ABI` stays 1. A model written
for v0.1.0 leaves `attached` unset (`NULL`) and works unchanged. The looper-rt
of a setup carries one version of these headers in `rt/runtime/contract/include`:
that is the one a component of a project is built against.

v0.3.0 adds `pull` at the end of `looper_device_host_t`, for a stream the
chip takes from a transmitting DMA channel, and `requested` at the end of
`looper_device_ops_t`, called when the board paces a stream's channel by a
request -- whatever source the project's contract names -- so that the chip
answers with one `push` or one `pull`. A model without transmit streams or
requests leaves `requested` unset; `LOOPER_CONTRACT_ABI` stays 1.

v0.4.0 adds to the end of `looper_device_host_t`: `schedule` and `cancel`
(a timer in simulated time), `set_analog` (an analog output), `publish` (a
value the window shows), `report` (what the chip notices, shown among the
faults), `uart_send` and `can_send`; to the end of `looper_device_ops_t`:
`input_changed` (an input line such as CS or RESET); and the structures
`looper_spi_device_ops_t`, `looper_i2c_device_ops_t`, `looper_uart_peer_ops_t`
and `looper_can_node_ops_t` for devices without a register file. A model
that uses none of them is unchanged; `LOOPER_CONTRACT_ABI` stays 1.

v0.5.0 adds `looper_context.h`: what a port of an RTOS needs of looper --
contexts with stacks of their own (`looper_rtos_host_t`: `create`,
`current`, `switch_to`, `destroy`, `critical`, `idle`, `set_port`,
`in_isr`, `name`), and the port's `may_switch`, which looper calls at an
interruption point where a switch is allowed. Every `switch_to` says why
(`looper_switch_reason_t`: yield, block, tick, ISR, race, start), and the
port's `tasks` lists its tasks (`looper_rtos_task_t`: context, name, state,
priority, stack in words, entry), so that a run shows which task ran when. A
port is written against it alone; the runtime defines `looper_rtos_host()`
in a build with `LOOPER_RTOS`. Nothing else changes; `LOOPER_CONTRACT_ABI`
stays 1.

v0.6.0 adds `blocks` at the end of `looper_pass_facts_t`: the basic blocks
the firmware ran in the pass, counted in a build compiled with
`-fsanitize-coverage=trace-pc` and 0 in any other. The runtime's time model
`cycles` turns them into target time. A model built against an older header
reads the fields before it unchanged; `LOOPER_CONTRACT_ABI` stays 1.

v0.7.0 adds `register_peek` at the end of `looper_device_ops_t`: a register
read without what reading does on the chip, so that a window can show the
registers of a simulated chip without clearing an interrupt or a ready bit.
It may be NULL; a model that leaves it out is unchanged, and
`LOOPER_CONTRACT_ABI` stays 1.

v0.8.0 adds `power_cut` at the end of `looper_device_ops_t`: the board lost
its power, so that a flash or an EEPROM on a bus leaves a write in flight
partly done, as the runtime does the microcontroller's own flash. It gets the
seed the cut was armed with. It is called on a power cut and on a reset that
takes the supply (power-on, brown-out), never on a reset that keeps it. It
may be NULL; a model that leaves it out is unchanged, and
`LOOPER_CONTRACT_ABI` stays 1.

v0.9.0 adds `memory_keep` and `memory_restore` at the end of
`looper_device_ops_t`, and `LOOPER_DEVICE_MEMORY_CAPACITY`: every life of the
firmware is a process of its own, so a flash or an EEPROM on a bus would lose
its contents at every reset. As a life ends -- any reset, a power cut after
`power_cut`, a jump, a fault -- the runtime takes the chip's non-volatile bytes
in pieces and keeps them under the chip's name; when the chip is bound and
named in the next life it hands them back, with their whole length, so that a
model refuses memory of another size. Both may be NULL; a model that leaves
them out keeps nothing, as before, and `LOOPER_CONTRACT_ABI` stays 1: no
member before them changed its meaning or its signature.

v0.10.0 adds `read_input` at the end of `looper_device_host_t`: the value of
one of the chip's analog inputs now, so that a chip on any bus whose
conversion a timer of its own ends reads what it senses at that moment; an
input the board did not wire reads NaN. It adds `paired_writes` at the end of
`looper_spi_frame_t` and `looper_i2c_frame_t`: a write of several registers in
one transfer as header (pointer) and data pairs, as a BME280 writes them. A
frame or a host that leaves them out (zero, NULL) behaves as before, and
`LOOPER_CONTRACT_ABI` stays 1.

v0.11.0 adds two functions at the end of `looper_device_host_t`, for a chip
with memory of its own. `memory_programming` says that the chip begins to
program or to erase a number of bytes: a power cut armed after a number of
bytes counts them with those of the microcontroller's flash and may come
inside the operation. `memory_changed` says which of the bytes of
`memory_keep` are new: the runtime takes them at once, so that a life whose
process is stopped from outside keeps them too. A chip model written for an
older version calls neither and works unchanged; one that calls them checks
first that the host has them (not `NULL`), since an older runtime does not.
`LOOPER_CONTRACT_ABI` stays 1.

## Checks

```console
$ cmake -S . -B build
$ cmake --build build
$ ctest --test-dir build --output-on-failure
```

They compile the headers as C11 and as C++17 with every warning an error,
write a chip model and a time model against them, and check that they define
no symbol.

## Licence

MIT, see `LICENSE`.
