package com.phonecam.app.protocol

import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.EOFException
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder

object PacketProtocol {
    const val PORT = 19800
    const val MAGIC_0: Byte = 0x50 // 'P'
    const val MAGIC_1: Byte = 0x43 // 'C'
    const val HEADER_SIZE = 16
    const val MAX_PAYLOAD_SIZE = 16 * 1024 * 1024

    const val TYPE_VIDEO: Byte = 0x01
    const val TYPE_AUDIO: Byte = 0x02
    const val TYPE_CONTROL: Byte = 0x03

    const val FLAG_KEYFRAME: Byte = 0x01

    data class Packet(
        val type: Byte,
        val flags: Byte,
        val timestampUs: Long,
        val payload: ByteArray
    )

    @Synchronized
    fun writePacket(
        out: DataOutputStream,
        type: Byte,
        flags: Byte,
        timestampUs: Long,
        payload: ByteArray,
        offset: Int = 0,
        length: Int = payload.size
    ) {
        val header = ByteBuffer.allocate(HEADER_SIZE).order(ByteOrder.BIG_ENDIAN)
        header.put(MAGIC_0)
        header.put(MAGIC_1)
        header.put(type)
        header.put(flags)
        header.putLong(timestampUs)
        header.putInt(length)

        out.write(header.array())
        out.write(payload, offset, length)
        out.flush()
    }

    fun readPacket(input: DataInputStream): Packet? {
        val headerBytes = ByteArray(HEADER_SIZE)
        try {
            input.readFully(headerBytes)
        } catch (_: EOFException) {
            return null
        }

        val buf = ByteBuffer.wrap(headerBytes).order(ByteOrder.BIG_ENDIAN)
        val m0 = buf.get()
        val m1 = buf.get()
        if (m0 != MAGIC_0 || m1 != MAGIC_1) {
            throw IOException("Invalid packet magic: $m0, $m1")
        }

        val type = buf.get()
        val flags = buf.get()
        val timestampUs = buf.getLong()
        val length = buf.getInt()
        if (length < 0 || length > MAX_PAYLOAD_SIZE) {
            throw IOException("Invalid packet length: $length")
        }

        val payload = ByteArray(length)
        input.readFully(payload)
        return Packet(type, flags, timestampUs, payload)
    }
}
