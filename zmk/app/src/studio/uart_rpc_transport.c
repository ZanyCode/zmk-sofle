/*
 * Copyright (c) 2024 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// RPC over USB serial (CDC ACM). Local changes: always listening (see rpc.c); output is dropped
// while no host has the port open (DTR low), and a full USB FIFO no longer makes the TX
// interrupt spin.

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/ring_buffer.h>

#include <zephyr/logging/log.h>
#include <zmk/studio/rpc.h>

LOG_MODULE_DECLARE(zmk_studio, CONFIG_ZMK_STUDIO_LOG_LEVEL);

/* change this to any other UART peripheral if desired */
#define UART_DEVICE_NODE DT_CHOSEN(zmk_studio_rpc_uart)

static const struct device *const uart_dev = DEVICE_DT_GET(UART_DEVICE_NODE);

// True while a host has the serial port open.
static bool host_listening(void) {
#if IS_ENABLED(CONFIG_UART_LINE_CTRL)
    uint32_t dtr = 0;
    if (uart_line_ctrl_get(uart_dev, UART_LINE_CTRL_DTR, &dtr) == 0) {
        return dtr != 0;
    }
#endif
    return true;
}

static void tx_notify(struct ring_buf *tx_ring_buf, size_t written, bool msg_done,
                      void *user_data) {
    if (!host_listening()) {
        zmk_rpc_tx_discard();
        return;
    }

    if (msg_done || (ring_buf_size_get(tx_ring_buf) > (ring_buf_capacity_get(tx_ring_buf) / 2))) {
#if IS_ENABLED(CONFIG_UART_INTERRUPT_DRIVEN)
        uart_irq_tx_enable(uart_dev);
#else
        struct ring_buf *tx_buf = zmk_rpc_get_tx_buf();
        uint8_t *buf;
        uint32_t claim_len;
        while ((claim_len = ring_buf_get_claim(tx_buf, &buf, tx_buf->size)) > 0) {
            for (int i = 0; i < claim_len; i++) {
                uart_poll_out(uart_dev, buf[i]);
            }

            ring_buf_get_finish(tx_buf, claim_len);
        }
#endif
    }
}

#if !IS_ENABLED(CONFIG_UART_INTERRUPT_DRIVEN)

static void uart_rx_main(void) {
    for (;;) {
        uint8_t c;
        if (uart_poll_in(uart_dev, &c) < 0) {
            k_sleep(K_MSEC(1));
            continue;
        }

        if (!zmk_rpc_rx_accept(ZMK_TRANSPORT_USB) ||
            ring_buf_put(zmk_rpc_get_rx_buf(), &c, 1) < 1) {
            LOG_WRN("Dropping an incoming RPC byte");
            continue;
        }
        zmk_rpc_rx_notify();
    }
}

K_THREAD_DEFINE(uart_transport_read_thread, CONFIG_ZMK_STUDIO_TRANSPORT_UART_RX_STACK_SIZE,
                uart_rx_main, NULL, NULL, NULL, CONFIG_ZMK_STUDIO_TRANSPORT_UART_RX_PRIORITY, 0, 0);

#endif

static int start_rx() {
#if IS_ENABLED(CONFIG_UART_INTERRUPT_DRIVEN)
    uart_irq_rx_enable(uart_dev);
#else
    k_thread_resume(uart_transport_read_thread);
#endif
    return 0;
}

static int stop_rx(void) {
#if IS_ENABLED(CONFIG_UART_INTERRUPT_DRIVEN)
    uart_irq_rx_disable(uart_dev);
#else
    k_thread_suspend(uart_transport_read_thread);
#endif
    return 0;
}

ZMK_RPC_TRANSPORT(uart, ZMK_TRANSPORT_USB, start_rx, stop_rx, NULL, tx_notify);

#if IS_ENABLED(CONFIG_UART_INTERRUPT_DRIVEN)

static void serial_cb(const struct device *dev, void *user_data) {
    if (!uart_irq_update(uart_dev)) {
        return;
    }

    if (uart_irq_rx_ready(uart_dev)) {
        // Read the FIFO empty; keep the bytes only if the RPC core takes this transport.
        bool accept = zmk_rpc_rx_accept(ZMK_TRANSPORT_USB);
        struct ring_buf *buf = zmk_rpc_get_rx_buf();
        uint32_t last_read;
        do {
            uint8_t *buffer;
            uint32_t len = accept ? ring_buf_put_claim(buf, &buffer, buf->size) : 0;
            if (len > 0) {
                last_read = uart_fifo_read(uart_dev, buffer, len);
                ring_buf_put_finish(buf, last_read);
            } else {
                uint8_t dummy;
                last_read = uart_fifo_read(uart_dev, &dummy, 1);
                if (last_read > 0) {
                    LOG_WRN("Dropping an incoming RPC byte");
                }
            }
        } while (last_read > 0);

        if (accept) {
            zmk_rpc_rx_notify();
        }
    }

    if (uart_irq_tx_ready(uart_dev)) {
        struct ring_buf *tx_buf = zmk_rpc_get_tx_buf();
        uint8_t *buf;
        uint32_t claim_len = ring_buf_get_claim(tx_buf, &buf, tx_buf->size);

        if (claim_len == 0) {
            uart_irq_tx_disable(uart_dev);
        } else {
            // Whatever the USB FIFO does not take now goes on the next TX-ready interrupt.
            int sent = uart_fifo_fill(uart_dev, buf, claim_len);
            ring_buf_get_finish(tx_buf, MAX(sent, 0));
        }
    }
}

#endif

static int uart_rpc_interface_init(void) {
    if (!device_is_ready(uart_dev)) {
        LOG_ERR("UART device not found!");
        return -ENODEV;
    }

#if IS_ENABLED(CONFIG_UART_INTERRUPT_DRIVEN)
    /* configure interrupt and callback to receive data */
    int ret = uart_irq_callback_user_data_set(uart_dev, serial_cb, NULL);

    if (ret < 0) {
        if (ret == -ENOTSUP) {
            printk("Interrupt-driven UART API support not enabled\n");
        } else if (ret == -ENOSYS) {
            printk("UART device does not support interrupt-driven API\n");
        } else {
            printk("Error setting UART callback: %d\n", ret);
        }
        return ret;
    }
#endif // IS_ENABLED(CONFIG_UART_INTERRUPT_DRIVEN)

    return 0;
}

SYS_INIT(uart_rpc_interface_init, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);
