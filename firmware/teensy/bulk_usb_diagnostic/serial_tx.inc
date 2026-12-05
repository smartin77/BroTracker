// Included only in the isolated, version-locked core copy and native fake test.
// Caller masks USB IRQ (not global interrupts) for admission plus bounded copy.
// No call to usb_serial_write on a busy head; no core wait/yield or printf path.
int brotracker_diag_serial_try_write(const void *data, uint32_t n)
{
    if (!usb_configuration) return -1;
    if (!n) return 0;
    if (n>512) n=512;
    uint32_t capacity=tx_available;
    if (!capacity) {
        uint32_t status=usb_transfer_status(tx_transfer+tx_head);
        if (status & 0x68) return -1;
        if (status & 0x80) return 0;
        capacity=TX_SIZE;
    }
    if (n>capacity) n=capacity;
    return usb_serial_write(data,n);
}
