/**
 * @file
 * @brief What a chip model offers the runtime, as types and nothing else.
 *
 * A chip model is the device and nothing around it: a register file, what
 * reading or writing a register does, and -- for a converter -- how often it
 * samples and what a sample makes of its inputs. How the firmware reaches the
 * registers, when a sample is taken and where its inputs come from is the
 * runtime's part: its register map and its sampler bind any model that
 * implements this. How a device frames an access is a property of the part,
 * so its description is here, as data a component can ship beside its model.
 *
 * A chip also acts on the board by itself: it pulls an interrupt line, it
 * hands data to a DMA channel or takes data from one, it wakes itself up
 * later, drives an analog output, and shows the window what it holds. A
 * chip without a register file -- a flash with commands, a GPS at a UART, a
 * CAN node -- answers its bus through the ops structures at the end of this
 * header. For that the runtime gives the model a
 * @ref looper_device_host_t when it binds it -- functions to call, so that
 * the model still knows nothing of the runtime. Which pin a line drives, and
 * which DMA channel a stream fills, the board decides when it wires the chip.
 *
 * This header declares no function and no object, and it is a repository of
 * its own, looper-rt-contracts, with a CMake target of its own,
 * `looper::device`. So a component kept in a repository of its own can
 * implement it and be built and tested without the runtime. Its version is
 * @ref LOOPER_CONTRACT_ABI in `looper_contract.h`, which tells such a
 * component that it was written against the contract the runtime binds it
 * with.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef LOOPER_DEVICE_H
#define LOOPER_DEVICE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "looper_contract.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Most inputs one sample of a chip model can take. */
#define LOOPER_DEVICE_INPUT_CAPACITY 8u

/** @brief Most output lines one chip model may have: interrupt, ready, alert. */
#define LOOPER_DEVICE_LINE_CAPACITY 8u

/** @brief Most DMA streams one chip model may feed. */
#define LOOPER_DEVICE_STREAM_CAPACITY 4u

/** @brief Most input lines one chip model may have: CS, RESET, LDAC, CONVST. */
#define LOOPER_DEVICE_INPUT_CAPACITY 8u

/** @brief Most timers one chip model may have planned at once. */
#define LOOPER_DEVICE_TIMER_CAPACITY 8u

/** @brief Most analog outputs one chip model may have: a DAC's channels. */
#define LOOPER_DEVICE_ANALOG_CAPACITY 4u

/** @brief Most values one chip model may publish. */
#define LOOPER_DEVICE_VALUE_CAPACITY 8u

/** @brief Bytes of one CAN frame's payload, classic CAN. */
#define LOOPER_DEVICE_CAN_PAYLOAD_CAPACITY 8u

/**
 * @brief Most bytes of memory one chip model keeps from one life to the next. Since v0.9.0.
 *
 * A 256-Mbit SPI-NOR flash. The runtime asks for no more than this, so that
 * a model that never answers 0 to `memory_keep` cannot fill a disk.
 */
#define LOOPER_DEVICE_MEMORY_CAPACITY (32u * 1024u * 1024u)

/** @brief No timer: what `schedule` answers when it cannot plan one. */
#define LOOPER_DEVICE_NO_TIMER 0u

/** @brief A CAN frame as a node model sends and receives it. */
typedef struct {
    /** @brief The identifier, 11 or 29 bits. */
    uint32_t id;
    /** @brief Whether the identifier has 29 bits. */
    bool extended;
    /** @brief Bytes of payload, at most LOOPER_DEVICE_CAN_PAYLOAD_CAPACITY. */
    uint8_t length;
    /** @brief The payload. */
    uint8_t data[LOOPER_DEVICE_CAN_PAYLOAD_CAPACITY];
} looper_device_can_frame_t;

/**
 * @brief What the runtime offers a chip model, handed to it when it is bound.
 *
 * Every function takes `context` first, which the model passes back as it
 * was given. Lines and streams are numbered by the chip, from zero, as its
 * own header says (an MCP23008's INT is its line 0); a line or a stream the
 * board did not wire is accepted and goes nowhere, as a pin that is not
 * connected.
 */
typedef struct {
    /** @brief Passed back to every function below. */
    void *context;

    /**
     * @brief Set an output line of the chip to a level, as its pin would be.
     *
     * The level is the electrical one: an active-low INT that asserts goes
     * low. Wired to a pin of the microcontroller, the pin follows, and an
     * interrupt on that pin's edge becomes due as on the board.
     */
    void (*set_line)(void *context, uint8_t line, bool high);

    /**
     * @brief Hand one element of a stream to the DMA channel wired to it.
     *
     * `width` bytes, little-endian, as wide as the channel's elements. The
     * element goes into the firmware's buffer at the simulated time of the
     * call, and half, complete and idle follow as for any channel.
     *
     * @retval true The channel runs and took the element.
     * @retval false Nothing took it: not wired, not started, or another width.
     */
    bool (*push)(void *context, uint8_t stream, const uint8_t *element, size_t width);

    /** @brief The simulated time, in microseconds. */
    uint64_t (*now_us)(void *context);

    /**
     * @brief Take the next element of a stream from the DMA channel wired to it.
     *
     * The other way round from `push`: the channel transmits from the
     * firmware's buffer, and `element` receives `width` bytes, little-endian,
     * at the simulated time of the call. Half and complete follow as for any
     * channel, so a chip that pulls on its own clock -- a DAC, a codec --
     * paces the transfer as the part would.
     *
     * @retval true The channel runs and handed over an element.
     * @retval false Nothing to take: not wired, not started, ended, or another width.
     */
    bool (*pull)(void *context, uint8_t stream, uint8_t *element, size_t width);

    /**
     * @brief Call `due` once, `after_us` from now in simulated time. Since v0.4.0.
     *
     * For what a chip does on its own clock that is not a sample: a flash
     * that clears its busy bit 3 ms after a write, a converter that is
     * ready some time after CONVST, a chip's own watchdog. `due` runs as an
     * event of the simulation, not inside the firmware's call, and gets the
     * number this returned. A reset of the firmware forgets every timer.
     *
     * @return The timer's number, or LOOPER_DEVICE_NO_TIMER when the chip
     *         has LOOPER_DEVICE_TIMER_CAPACITY planned already.
     */
    uint32_t (*schedule)(void *context, uint64_t after_us, void (*due)(void *chip, uint32_t timer), void *chip);

    /** @brief Forget a planned timer; one that ran or is unknown is ignored. Since v0.4.0. */
    void (*cancel)(void *context, uint32_t timer);

    /**
     * @brief Set an analog output of the chip, a DAC's voltage. Since v0.4.0.
     *
     * Wired to an analog channel, an ADC of the microcontroller or the
     * signal graph reads the value from then on.
     */
    void (*set_analog)(void *context, uint8_t output, double value);

    /**
     * @brief Publish a value of the chip under a name, so that the window shows it. Since v0.4.0.
     *
     * The first call with a name makes it a value of the chip (at most
     * LOOPER_DEVICE_VALUE_CAPACITY); every call records it at the simulated
     * time. `name` and `unit` have to outlive the binding: give literals.
     */
    void (*publish)(void *context, const char *name, double value, const char *unit);

    /**
     * @brief Report what the chip notices about how it is used. Since v0.4.0.
     *
     * A write while the chip is busy, a command it does not know, a read of
     * a register before its conversion ended: the window shows the sentence
     * among the faults of the run, under the chip's name.
     */
    void (*report)(void *context, const char *text);

    /**
     * @brief Send bytes from the chip to the microcontroller's UART it is wired to. Since v0.4.0.
     *
     * They arrive in the wire's timing, one after another.
     *
     * @retval false Not wired to a UART, or the port's queue is full.
     */
    bool (*uart_send)(void *context, const uint8_t *data, size_t length);

    /**
     * @brief Send a CAN frame from the chip onto the bus it is wired to. Since v0.4.0.
     *
     * @retval false Not wired to a CAN bus, or the bus took no frame.
     */
    bool (*can_send)(void *context, const looper_device_can_frame_t *frame);

    /**
     * @brief The value of an analog input of the chip now, in its own units. Since v0.10.0.
     *
     * The inputs are those a sample is handed (`sample`), in the chip's
     * order: the board wires them to analog channels of the simulation. A
     * chip that measures on a clock of its own -- a sensor whose conversion
     * a timer ends, on any bus -- reads what it senses here, at the moment
     * the conversion ends, rather than waiting for a sample. An input the
     * board did not wire reads NaN, so that the chip keeps what it had.
     * May be NULL in a runtime older than v0.10.0.
     */
    double (*read_input)(void *context, uint8_t input);

    /**
     * @brief The chip begins to program or to erase `length` bytes of its own memory. Since v0.11.0.
     *
     * A power cut armed "after N bytes" counts these bytes together with
     * those of the microcontroller's flash, and may come inside this
     * operation. Then the power goes here: the runtime calls `power_cut` and
     * takes the memory with `memory_keep` before this returns, and it does
     * not return, since the firmware's life is over. So the model calls it as
     * the last step of beginning the operation: what is in flight is noted
     * already, so that `power_cut` can tear it, and nothing of it is done.
     *
     * @param length The bytes this operation programs or erases, as the part
     *        does them: those the firmware sent, or the whole sector.
     * @param erase Whether it erases; a cut can be armed for one of the two.
     *
     * May be NULL in a runtime older than v0.11.0, which counts only the
     * microcontroller's flash.
     */
    void (*memory_programming)(void *context, size_t length, bool erase);

    /**
     * @brief `length` bytes from `offset` on of what the chip keeps without power are new now. Since v0.11.0.
     *
     * In the numbering of `memory_keep`, which the runtime asks for exactly
     * these bytes before this returns, to put them where the next life finds
     * them. A life that ends without the runtime -- its process is stopped
     * from outside -- then keeps them too. Call it when an operation is over;
     * once for each stretch, if it changed several (a sector and its wear
     * count). The end of a life takes the whole memory as before, so a model
     * that never calls it loses only what a stopped process would have kept.
     *
     * May be NULL in a runtime older than v0.11.0.
     */
    void (*memory_changed)(void *context, size_t offset, size_t length);
} looper_device_host_t;

/**
 * @brief What a chip model implements.
 *
 * `chip` is the model's own state, owned by whoever attaches it. A device
 * with no conversion leaves `interval_us` and `sample` NULL.
 */
typedef struct {
    /**
     * @brief Read one register, with whatever reading it does on the chip.
     *
     * Side effects belong here, not in the binding: a status register that
     * clears on read clears because the chip says so, whichever bus asked.
     * An address the chip does not have reads as zero.
     */
    uint8_t (*register_read)(void *chip, uint16_t address);

    /**
     * @brief Write one register, with whatever writing it does on the chip.
     *
     * An address the chip does not have is ignored.
     */
    void (*register_write)(void *chip, uint16_t address, uint8_t value);

    /**
     * @brief Microseconds from one sample to the next, as the registers say.
     *
     * Zero means the chip does not convert at the moment, for example
     * because the firmware has not started it.
     */
    uint64_t (*interval_us)(const void *chip);

    /**
     * @brief Take one sample of the given inputs.
     *
     * The inputs are what the chip sees, in the chip's own order and units.
     * They are handed in rather than fetched, which is what keeps the model
     * free of the runtime.
     *
     * @retval true The chip reports a new sample, so its ready line goes.
     */
    bool (*sample)(void *chip, const double *inputs, size_t count);

    /**
     * @brief The chip is bound: keep `host` to act on the board later. May be NULL.
     *
     * `host` lives as long as the binding does. The model sets its lines to
     * their reset levels here, since a pin wired later takes the level the
     * line has then.
     */
    void (*attached)(void *chip, const looper_device_host_t *host);

    /**
     * @brief The DMA channel wired to a stream was requested: move one element now. May be NULL.
     *
     * A channel the board paces by a request -- a timer, a pin, a line of this
     * or another chip, the end of another channel; whatever the project's
     * contract names -- does not wait for the chip. At each request the
     * runtime calls this, and the chip answers with one `push` (a receiving
     * channel) or one `pull` (a transmitting one) on that stream, as a
     * peripheral answers a DMA request. Which request it is the chip does not
     * know and need not: the same model serves any microcontroller.
     */
    void (*requested)(void *chip, uint8_t stream);

    /**
     * @brief An input line of the chip changed its level. May be NULL. Since v0.4.0.
     *
     * The level is the electrical one, as for `set_line`. The board wires an
     * output pin of the microcontroller to the input; the chip numbers its
     * inputs itself, from zero, as its header says.
     */
    void (*input_changed)(void *chip, uint8_t input, bool high);

    /**
     * @brief Read one register as it stands, without what reading it does. May be NULL. Since v0.7.0.
     *
     * A window that shows the registers must not change them: reading an
     * MCP23017's INTCAP clears its interrupt, reading a status register
     * clears its ready bits, and a look at them would take that from the
     * firmware. This answers what `register_read` would return and changes
     * nothing. A model that leaves it NULL is read only where reading has no
     * effect, which only its description can tell. An address the chip does
     * not have reads as zero.
     */
    uint8_t (*register_peek)(const void *chip, uint16_t address);

    /**
     * @brief The board lost its power, and the chip with it. May be NULL. Since v0.8.0.
     *
     * Called once, at the moment the power goes: a power cut a client or a
     * chain armed, or a reset that takes the supply (power-on, brown-out). A
     * reset that keeps the supply -- software, watchdog, the reset pin -- a
     * jump into another image, a fault and the end of the simulation do not
     * call it. What the chip was changing in its memory is left partly done
     * here, as the part leaves a page program or an erase that the power
     * interrupts; what it keeps beyond the power has to be written where the
     * next life finds it before this returns. The board is gone: the chip
     * does not act on it from here, and no timer it planned runs again.
     *
     * `seed` is the seed the cut was armed with (0 for none), so that a
     * model tears the same bits every time, as the runtime does the
     * microcontroller's own flash: of the bits that were to change, those for
     * which a hash of the seed, the word's offset and the bit holds.
     */
    void (*power_cut)(void *chip, uint64_t seed);

    /**
     * @brief Copy out what the chip keeps without power, from `offset` on. May be NULL. Since v0.9.0.
     *
     * Every life of the firmware is a process of its own, and the chip is
     * built anew in each: a flash or an EEPROM on a bus would forget its
     * contents at every reset, where the part keeps them. So, as a life ends
     * -- a reset of any cause, a power cut (after `power_cut` tore the write
     * in flight), a jump into another image, a fault -- the runtime asks the
     * chip for the bytes it keeps without power, in pieces from offset 0 on,
     * until it answers 0 or LOOPER_DEVICE_MEMORY_CAPACITY bytes were taken,
     * and keeps them under the chip's name for the next life. A model that
     * calls the host's `memory_changed` is asked for those bytes at once.
     *
     * The model copies at most `capacity` bytes of its memory from `offset`
     * on into `bytes` and answers how many it copied. What the pieces are is
     * the model's: the array of a flash, the array and a status register of
     * an EEPROM, as long as `memory_restore` reads them back the same way.
     * Only what the part keeps without power belongs here; a register that a
     * power-on resets does not. A write in flight at a reset that keeps the
     * supply goes on in the part: the model counts it done.
     */
    size_t (*memory_keep)(const void *chip, size_t offset, uint8_t *bytes, size_t capacity);

    /**
     * @brief Take back what the last life kept, from `offset` on. May be NULL. Since v0.9.0.
     *
     * Called when the chip is bound and gets its name, before the firmware's
     * first line, in pieces in order from offset 0 on; `total` is the length
     * of all that was kept, the same in every call, so that a model refuses
     * memory of another size -- another part, another configuration -- at
     * the first piece and starts as the part leaves the factory. Not called
     * for a chip that kept nothing: the first life of a run, unless the run
     * was started with given contents.
     */
    void (*memory_restore)(void *chip, size_t offset, const uint8_t *bytes, size_t length, size_t total);
} looper_device_ops_t;

/**
 * @brief An SPI device without a register file: it answers a whole transfer. Since v0.4.0.
 *
 * A flash with its command set, an SD card, a display controller. `rx` has
 * `length` bytes and comes zeroed; what the device does not set stays zero.
 *
 * @retval true The device answered; false is a device that does not.
 */
typedef struct {
    bool (*transfer)(void *chip, const uint8_t *tx, uint8_t *rx, size_t length);
} looper_spi_device_ops_t;

/**
 * @brief An I2C device without a register file: it answers a whole transaction. Since v0.4.0.
 *
 * `tx` is what the firmware wrote (may be NULL with `tx_length` 0), `rx`
 * what it reads (may be NULL with `rx_length` 0).
 *
 * @retval true The device acknowledged.
 */
typedef struct {
    bool (*exchange)(void *chip, const uint8_t *tx, size_t tx_length, uint8_t *rx, size_t rx_length);
} looper_i2c_device_ops_t;

/**
 * @brief A peer at a UART port: a GPS module, a modem. Since v0.4.0.
 *
 * It takes what the firmware wrote here, and answers when it is ready with
 * the host's `uart_send` -- now, or later from a timer.
 */
typedef struct {
    void (*received)(void *chip, const uint8_t *data, size_t length);
} looper_uart_peer_ops_t;

/**
 * @brief A node on a CAN bus. Since v0.4.0.
 *
 * It sees every frame the firmware sends, as a node on a bus does, and
 * answers with the host's `can_send`.
 */
typedef struct {
    void (*received)(void *chip, const looper_device_can_frame_t *frame);
} looper_can_node_ops_t;

/**
 * @brief How a device frames an SPI transfer.
 *
 * The header comes first, then one data byte per register. A transfer whose
 * header is shorter than `header_length`, or whose select bits do not match,
 * is not answered: that is a device ignoring a command not meant for it.
 *
 * The AS8510: `{.read_mask = 0x80, .read_value = 0x80, .address_mask = 0x7F,
 * .header_length = 1, .auto_increment = true}`. The MCP23S08: an opcode
 * `0100 0 A1 A0 R/W` and then the register, so `{.select_mask = 0xF8,
 * .select_value = 0x40, .read_mask = 0x01, .read_value = 0x01,
 * .address_byte = 1, .address_mask = 0xFF, .header_length = 2,
 * .auto_increment = true}`.
 */
typedef struct {
    /** @brief Bits of the first byte that must match `select_value`; zero for none. */
    uint8_t select_mask;
    /** @brief What those bits are for this device. */
    uint8_t select_value;
    /** @brief Bits of the first byte that say read or write. */
    uint8_t read_mask;
    /** @brief What those bits are on a read; anything else is a write. */
    uint8_t read_value;
    /** @brief Which header byte carries the register address. */
    uint8_t address_byte;
    /** @brief The bits of that byte that are the address. */
    uint8_t address_mask;
    /** @brief How far the address sits above bit zero within those bits. */
    uint8_t address_shift;
    /** @brief Bytes before the data; at least one, at most four. */
    uint8_t header_length;
    /**
     * @brief Whether each data byte addresses the register after the last.
     *
     * The address wraps within `address_mask`, as a device's counter does.
     * When false every data byte addresses the same register.
     */
    bool auto_increment;
    /**
     * @brief Whether a write is pairs of a header and a data byte. Since v0.10.0.
     *
     * A BME280 writes several registers in one transfer as address and data
     * pairs (Bosch BME280 datasheet, 6.3.1 "SPI write"): every second byte
     * after the first data byte is the header of the next register, not
     * data. Only for a one-byte header. Reads stay a burst.
     */
    bool paired_writes;
} looper_spi_frame_t;

/**
 * @brief How a device frames an I2C transaction.
 *
 * The first bytes written are the register pointer, high byte first; the
 * rest of a write is stored from there on, or, with `paired_writes`, is
 * data and pointer in turn. A read that writes nothing
 * carries on from where the pointer stands, and a read before any pointer
 * was ever set is not acknowledged.
 */
typedef struct {
    /** @brief Bytes of the register pointer: one or two. */
    uint8_t pointer_length;
    /** @brief Whether the pointer advances across a burst. */
    bool auto_increment;
    /**
     * @brief Whether a write is pairs of a register pointer and a data byte. Since v0.10.0.
     *
     * A BME280 writes several registers in one transaction as pointer and
     * data pairs (Bosch BME280 datasheet, 6.2.1 "I2C write"), where a burst
     * would store the second pointer as data. With this every data byte is
     * followed by the pointer of the next one. Reads stay a burst.
     */
    bool paired_writes;
} looper_i2c_frame_t;

#ifdef __cplusplus
}
#endif

#endif /* LOOPER_DEVICE_H */
