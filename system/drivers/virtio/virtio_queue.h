#ifndef VIRTQUEUE_H 
#define VIRTQUEUE_H 
/* An interface for efficient virtio implementation. 
 * 
 * This header is BSD licensed so anyone can use the definitions 
 * to implement compatible drivers/servers. 
 * 
 * Copyright 2007, 2009, IBM Corporation 
 * Copyright 2011, Red Hat, Inc 
 * All rights reserved. 
 * 
 * Redistribution and use in source and binary forms, with or without 
 * modification, are permitted provided that the following conditions 
 * are met: 
 * 1. Redistributions of source code must retain the above copyright 
 *    notice, this list of conditions and the following disclaimer. 
 * 2. Redistributions in binary form must reproduce the above copyright 
 *    notice, this list of conditions and the following disclaimer in the 
 *    documentation and/or other materials provided with the distribution. 
 * 3. Neither the name of IBM nor the names of its contributors 
 *    may be used to endorse or promote products derived from this software 
 *    without specific prior written permission. 
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS ''AS IS'' AND 
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE 
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE 
 * ARE DISCLAIMED.  IN NO EVENT SHALL IBM OR CONTRIBUTORS BE LIABLE 
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL 
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS 
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) 
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT 
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY 
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF 
 * SUCH DAMAGE. 
 */ 
#include <stdint.h> 
 
/* продолжение цепочки через next */ 
#define VIRTQ_DESC_F_NEXT       1 
/* только запись (иначе только чтение) */ 
#define VIRTQ_DESC_F_WRITE      2 
/* внутри список дескрипторов */ 
#define VIRTQ_DESC_F_INDIRECT   4 
 
/* хинт от устройства: не дёргай при добавлении буфера (не гарантия, просто оптимизация) */ 
#define VIRTQ_USED_F_NO_NOTIFY  1 
/* хинт от драйвера: не шли IRQ на каждый буфер (не гарантия, просто оптимизация) */ 
#define VIRTQ_AVAIL_F_NO_INTERRUPT      1 
 
/* indirect-дескрипторы */ 
#define VIRTIO_F_INDIRECT_DESC    28 
 
/* поля avail_event / used_event */ 
#define VIRTIO_F_EVENT_IDX        29 
 
/* произвольная раскладка дескрипторов */ 
#define VIRTIO_F_ANY_LAYOUT       27 
 
/* Дескриптор virtqueue (16 байт), связывается через next. */ 
struct virtq_desc { 
        /* физ. адрес в госте */ 
        le64 addr; 
        /* длина */ 
        le32 len; 
        /* флаги выше */ 
        le16 flags; 
        /* свободные дескрипторы тоже тут в списке */ 
        le16 next; 
}; 
 
struct virtq_avail { 
        le16 flags; 
        le16 idx; 
        le16 ring[]; 
        /* при VIRTIO_F_EVENT_IDX: le16 used_event */ 
}; 
 
/* le32 тут ради паддинга */ 
struct virtq_used_elem { 
        /* начало цепочки в used */ 
        le32 id; 
        /* сколько байт записали в цепочку */ 
        le32 len; 
}; 
 
struct virtq_used { 
        le16 flags; 
        le16 idx; 
        struct virtq_used_elem ring[]; 
        /* при VIRTIO_F_EVENT_IDX: le16 avail_event */ 
}; 
 
struct virtq { 
        unsigned int num; 
 
        struct virtq_desc *desc; 
        struct virtq_avail *avail; 
        struct virtq_used *used; 
}; 
 
static inline int virtq_need_event(uint16_t event_idx, uint16_t new_idx, uint16_t old_idx) 
{ 
         return (uint16_t)(new_idx - event_idx - 1) < (uint16_t)(new_idx - old_idx); 
} 
 
/* адреса event idx (только с VIRTIO_F_EVENT_IDX) */ 
static inline le16 *virtq_used_event(struct virtq *vq) 
{ 
        /* used_event лежит в конце кольца avail (для совместимости) */ 
        return &vq->avail->ring[vq->num]; 
} 
 
static inline le16 *virtq_avail_event(struct virtq *vq) 
{ 
        /* avail_event лежит в конце кольца used (для совместимости) */ 
        return (le16 *)&vq->used->ring[vq->num]; 
} 
#endif /* VIRTQUEUE_H */
