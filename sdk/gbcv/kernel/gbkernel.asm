;=========================================================================
; gbkernel - the ColecoVision side of a Game Boy running on the rev C cart.
;
; The cart emulates the Game Boy and turns each picture into Graphics II
; tiles and the sound into PSG bytes. This kernel, served as the fixed bank
; at $8000, does one thing each TV frame: at the start of vertical blank it
; reports the controller to the cart, takes that frame's command list at
; $9000, and runs it.
;
; The list is in the kernel's own 8K ($8000-$9FFF): the cart serves $9000-
; $9FFF from the list's bank (A12 picks it), so through a frame A13-A15
; stay as they are and the console's /8000 select stays the one active,
; but for the frame start's selects at $FF80+. A list is 4K at most (a
; frame's time holds about 2,600 bytes).
;
; Frame start (NMI, then the kernel leaves its wait loop):
;   read $FFC0+dirs     joystick bits 0-3 as read (low = pressed)
;   read $FFE0+key      keypad nibble as read ($F = none)
;   read $FFD0+fires    bit 0 left fire, bit 1 right fire (low = pressed)
;   read $FFF0+seq      seq counts frames mod 16; the cart answers this read
;                       by putting the next list at $9000 (an empty one if
;                       it has none ready). Each list runs once.
;
; Assembled with -DCONTROLLER2 (parrotcart_frames(... CONTROLLER2), which is
; cvframes_controller2()), it reads controller 2 too ($FF, as $FC) and
; reports it 64 lower, between the fire buttons and seq:
;   read $FF80+dirs     controller 2's joystick
;   read $FFA0+key      its keypad
;   read $FF90+fires    its fire buttons
; That puts the list 179 T later (count 660 for the frame's start, not 480)
; and so 179 T more between lists that run back to back. Without it the
; image is byte for byte the one from before controller 2.
;
; Assembled with -DSPINNER (parrotcart_frames(... SPINNER), which is
; cvframes_spinner(); it implies CONTROLLER2), it counts a spinner on port 1:
; the Super Action Controller's wheel, the Driving Module's steering wheel,
; or the Roller Controller's X. Each step of one pulls INT, and the BIOS's
; RST 38 jumps to $801E: spin_isr reads port 1 in joystick mode and counts
; SPIN ($7003) up when bit 4 is low and bit 5 high, down when both are low,
; as the BIOS's own spinner routine does. It reads port 2 too, as that
; routine does, but doesn't count it. It saves AF in AF' and touches
; nothing else: no VDP port, so a step between a list's two VDP control
; writes is harmless. The controllers stay in joystick mode but for the
; keypad reads, which run with interrupts off (97 T: a step then waits
; for them). After the reports above:
;   read $FFB0+spin     the spinner: the low nibble of SPIN_REP ($7004), a
;                       count that follows SPIN by at most 7 a frame (the
;                       rest comes in the frames after), so the cart can
;                       tell the way from the nibble alone. 32 or more
;                       behind, 16 of them are dropped each frame (the
;                       nibble stays as it was), so a spinner turned faster
;                       than 7 steps a frame loses steps but never reads
;                       as turning the other way
; Costs: a step is 150 T in MAME (151 on the console, whose INTACK has the
; M1 wait too): IM 1's 13, JP $801E at $0038 11, JP spin_isr 11, spin_isr
; at most 115. The frame's start is 830 (170 more than CONTROLLER2's), 703
; between lists back to back. MAME pulls INT at most every 3 ms (333 steps
; a second, 6 in a frame, 2 in a vertical blank), so a list keeps 2 steps'
; time (302 T) spare in its vertical blank part and 6 (906 T) in its frame
; (cvframes.h: CVF_SPIN_*). A spinner turned faster than that takes 151 T a
; step more from the list. The plain and CONTROLLER2 images are as before.
;
; A list, at $9000:
;   vertical blank part, VRAM writes as fast as the Z80 goes
;     1 lo hi n d*n     VRAM run: address lo, hi|$40, n bytes (1-255)
;     2 n d*n           PSG bytes
;     3 v r             VDP register r ($80|r) = v
;     0                 end of the vertical blank part
;   active display part, VRAM writes 31 T apart (the console's floor is 28)
;     1 lo hi n d*n     VRAM run
;     2 n d*n           PSG bytes
;     0                 end of the list: wait for the next frame
;
; Costs in T, counting the ColecoVision's wait state on every M1 fetch, and
; ~29 T of PSG READY on each PSG write (gbcv/src/list.rs has them as
; constants, and the cart keeps every list inside its frame by them):
;   vertical blank:  run 106 + 23n, PSG 75 + 52n, register 114, end 54
;   active display:  run 106 + 31n, PSG 75 + 52n, end 52
; and the frame's start, from the NMI to the first command: about 480 (660
; with CONTROLLER2, 830 with SPINNER, and 151 a spinner step)
;
; VRAM: patterns $0000, colours $2000, names $1800, sprites off ($1B00 =
; $D0). The cart never writes slot 0 of a third, which stays all zero:
; colour 0 shows the backdrop (R7), the border.
;
;   sjasmplus --nologo --sym=gbkernel.sym gbkernel.asm -> gbkernel.bin (16K)
;=========================================================================
                DEVICE  NOSLOT64K
        IFDEF SPINNER                           ; (SPINNER reports at $FFB0, a CONTROLLER2 select)
        IFNDEF CONTROLLER2
                DEFINE  CONTROLLER2
        ENDIF
        ENDIF

PSG             EQU     0xFF
VDP_DATA        EQU     0xBE
VDP_CTRL        EQU     0xBF
KEY_MODE        EQU     0x80            ; out: the controllers read the keypad
JOY_MODE        EQU     0xC0            ; out: the controllers read the joystick
CTRL1           EQU     0xFC
CTRL2           EQU     0xFF            ; in: controller 2 (out: the PSG)
STACK_TOP       EQU     0x7400
FRAMES          EQU     0x7000          ; NMIs so far
SEEN            EQU     0x7001          ; FRAMES when the last frame started
SEQ             EQU     0x7002          ; frames started
SPIN            EQU     0x7003          ; SPINNER: spinner steps (spin_isr's)
SPIN_REP        EQU     0x7004          ; ...and as reported, at most 7 a frame behind
LIST            EQU     0x9000          ; (cvframes.h: CVF_LIST_AT)

                ORG     0x8000
                DB      0x55,0xAA               ; skip the BIOS title screen
                DW      0,0,0,0
                DW      start
        IFDEF SPINNER
                DUP     6
                ret
                nop
                nop
                EDUP
                jp      spin_isr                ; $801E: RST 38, the controllers' INT
        ELSE
                DUP     7
                ret
                nop
                nop
                EDUP
        ENDIF
                jp      nmi                     ; $8021
                DB      "GAME BOY/SD CART/2026",0

; vertical blank: count it. No port reads here: a status read between the
; two halves of a VRAM address would wreck the address.
nmi:            push    af
                ld      a,(FRAMES)
                inc     a
                ld      (FRAMES),a
                pop     af
                retn

        IFDEF SPINNER
; a spinner step on port 1 (INT): count it, by bits 4 and 5 in joystick
; mode. The controllers are in joystick mode whenever interrupts are on.
; T with the M1 waits: 87 no step, 104 down, 115 up.
spin_isr:       ex      af,af'                  ; 5
                in      a,(CTRL1)               ; 12
                and     0x30                    ; 8
                jr      z,.down                 ; 13 / 8: both low, down
                cp      0x20                    ; 8
                jr      nz,.done                ; 13 / 8: bit 4 high, no step
                ld      a,(SPIN)                ; 14
                inc     a                       ; 5
                ld      (SPIN),a                ; 14
                in      a,(CTRL2)               ; 12: port 2 too, as the BIOS reads it
                ex      af,af'                  ; 5
                ei                              ; 5
                ret                             ; 11
.down:          ld      a,(SPIN)
                dec     a
                ld      (SPIN),a
.done:          in      a,(CTRL2)
                ex      af,af'
                ei
                ret
        ENDIF

start:          di
                ld      sp,STACK_TOP
                im      1
                call    psg_init
                call    vdp_init
                xor     a
                ld      (FRAMES),a
                ld      (SEEN),a
                ld      (SEQ),a
        IFDEF SPINNER
                ld      (SPIN),a
                ld      (SPIN_REP),a
                out     (JOY_MODE),a            ; joystick mode, where spin_isr reads the steps
                ei
        ENDIF
                in      a,(VDP_CTRL)            ; clear F
                ld      a,0xE0                  ; 16K, display on, vertical blank NMI on
                out     (VDP_CTRL),a
                ld      a,0x81
                out     (VDP_CTRL),a

        IFDEF SPINNER
; The frame's start with SPINNER: the controllers in joystick mode but for
; the keypad reads, which run with interrupts off; then the reports as
; CONTROLLER2's, and the spinner's.
frame:          ld      hl,FRAMES
                ld      a,(SEEN)
.wait:          cp      (hl)
                jr      z,.wait
                ld      a,(hl)
                ld      (SEEN),a
                in      a,(VDP_CTRL)            ; F off, so the next vertical blank raises NMI
                ld      h,0xFF
                in      a,(CTRL2)               ; controller 2's joystick (joystick mode since the last frame)
                ld      c,a
                in      a,(CTRL1)               ; joystick: bits 0-3, left fire bit 6
                ld      e,a
                di                              ; (a step waits for joystick mode again)
                out     (KEY_MODE),a
                and     0x0F
                or      0xC0
                ld      l,a
                ld      a,(hl)                  ; report the joystick (the keypad's settling time)
                in      a,(CTRL1)               ; keypad: bits 0-3, right fire bit 6
                ld      d,a
                in      a,(CTRL2)               ; controller 2's keypad
                out     (JOY_MODE),a
                ei
                ld      b,a
                ld      a,d
                and     0x0F
                or      0xE0
                ld      l,a
                ld      a,(hl)                  ; report the keypad
                ld      a,e
                rlca
                rlca                            ; left fire to bit 0
                and     1
                ld      e,a
                ld      a,d
                rlca
                rlca
                rlca                            ; right fire to bit 1
                and     2
                or      e
                or      0xD0
                ld      l,a
                ld      a,(hl)                  ; report the fire buttons
                ld      a,c                     ; controller 2, 64 lower
                and     0x0F
                or      0x80
                ld      l,a
                ld      a,(hl)                  ; its joystick ($FF80+)
                ld      a,b
                and     0x0F
                or      0xA0
                ld      l,a
                ld      a,(hl)                  ; its keypad ($FFA0+)
                ld      a,c
                rlca
                rlca
                and     1
                ld      c,a
                ld      a,b
                rlca
                rlca
                rlca
                and     2
                or      c
                or      0x90
                ld      l,a
                ld      a,(hl)                  ; its fire buttons ($FF90+)
                ld      a,(SPIN_REP)            ; the spinner: SPIN_REP follows SPIN, 7 a frame at most
                ld      b,a
                ld      a,(SPIN)                ; (spin_isr's, read once)
                sub     b                       ; SPIN_REP behind by this
                jp      p,.up
                cp      0xE0
                jr      nc,.down7
                ld      a,b                     ; 32 or more behind: 16 of them dropped
                sub     16                      ; (the nibble reported is the same)
                ld      b,a
                ld      a,0xF9
                jr      .rep
.down7:         cp      0xF9                    ; -7 or more: all of it
                jr      nc,.rep
                ld      a,0xF9
                jr      .rep
.up:            cp      0x20
                jr      c,.up7
                ld      a,b
                add     a,16
                ld      b,a
                ld      a,7
                jr      .rep
.up7:           cp      8
                jr      c,.rep
                ld      a,7
.rep:           add     a,b
                ld      (SPIN_REP),a
                and     0x0F
                or      0xB0
                ld      l,a
                ld      a,(hl)                  ; report the spinner ($FFB0+)
                ld      a,(SEQ)
                inc     a
                ld      (SEQ),a
                and     0x0F
                or      0xF0
                ld      l,a
                ld      a,(hl)                  ; the cart puts this frame's list at $9000
                ld      hl,LIST
        ELSE
frame:          ld      hl,FRAMES
                ld      a,(SEEN)
.wait:          cp      (hl)
                jr      z,.wait
                ld      a,(hl)
                ld      (SEEN),a
                in      a,(VDP_CTRL)            ; F off, so the next vertical blank raises NMI
                out     (JOY_MODE),a
                ld      h,0xFF
        IFDEF CONTROLLER2
                in      a,(CTRL2)               ; controller 2's joystick, the same bits
                ld      c,a
        ENDIF
                in      a,(CTRL1)               ; joystick: bits 0-3, left fire bit 6
                ld      e,a
                out     (KEY_MODE),a
                and     0x0F
                or      0xC0
                ld      l,a
                ld      a,(hl)                  ; report the joystick
                in      a,(CTRL1)               ; keypad: bits 0-3, right fire bit 6
                ld      d,a
                and     0x0F
                or      0xE0
                ld      l,a
                ld      a,(hl)                  ; report the keypad
                ld      a,e
                rlca
                rlca                            ; left fire to bit 0
                and     1
                ld      e,a
                ld      a,d
                rlca
                rlca
                rlca                            ; right fire to bit 1
                and     2
                or      e
                or      0xD0
                ld      l,a
                ld      a,(hl)                  ; report the fire buttons
        IFDEF CONTROLLER2
                ld      a,c                     ; controller 2, the same way, 64 lower
                and     0x0F
                or      0x80
                ld      l,a
                ld      a,(hl)                  ; its joystick ($FF80+)
                in      a,(CTRL2)               ; its keypad (KEY_MODE is both controllers')
                ld      b,a
                and     0x0F
                or      0xA0
                ld      l,a
                ld      a,(hl)                  ; its keypad ($FFA0+)
                ld      a,c
                rlca
                rlca
                and     1
                ld      c,a
                ld      a,b
                rlca
                rlca
                rlca
                and     2
                or      c
                or      0x90
                ld      l,a
                ld      a,(hl)                  ; its fire buttons ($FF90+)
        ENDIF
                ld      a,(SEQ)
                inc     a
                ld      (SEQ),a
                and     0x0F
                or      0xF0
                ld      l,a
                ld      a,(hl)                  ; the cart puts this frame's list at $9000
                ld      hl,LIST
        ENDIF

; ---- vertical blank part -------------------------------------------------
vop:            ld      a,(hl)                  ; 8
                inc     hl                      ; 7
                dec     a                       ; 5
                jr      z,v_run                 ; 13 / 8
                dec     a
                jr      z,v_psg
                dec     a
                jr      z,v_reg
                ; 0: on to the active display part

; ---- active display part -------------------------------------------------
aop:            ld      a,(hl)
                inc     hl
                dec     a
                jr      z,a_run
                dec     a
                jr      z,a_psg
                jp      frame                   ; 0: the list is done

v_run:          ld      c,VDP_CTRL
                outi                            ; address low
                outi                            ; address high | $40
                ld      b,(hl)
                inc     hl
                ld      c,VDP_DATA
                otir                            ; 23 T a byte
                jp      vop

v_psg:          ld      b,(hl)
                inc     hl
                ld      c,PSG
                otir
                jp      vop

v_reg:          ld      c,VDP_CTRL
                outi
                outi
                jp      vop

a_run:          ld      c,VDP_CTRL
                outi
                outi
                ld      b,(hl)
                inc     hl
                ld      c,VDP_DATA
.byte:          outi                            ; 18
                jr      nz,.byte                ; 13: 31 T a byte
                jp      aop

a_psg:          ld      b,(hl)
                inc     hl
                ld      c,PSG
                otir
                jp      aop

; ---- setup ----------------------------------------------------------------
psg_init:       ld      a,0x9F
                out     (PSG),a
                ld      a,0xBF
                out     (PSG),a
                ld      a,0xDF
                out     (PSG),a
                ld      a,0xFF
                out     (PSG),a
                ret

vdp_init:       ld      hl,vdp_regs
                ld      b,16
                ld      c,VDP_CTRL
                otir
                xor     a                       ; clear all 16K
                out     (VDP_CTRL),a
                ld      a,0x40
                out     (VDP_CTRL),a
                ld      de,0x4000
.clr:           xor     a
                out     (VDP_DATA),a
                dec     de
                ld      a,d
                or      e
                jr      nz,.clr
                xor     a                       ; $1B00: no sprites
                out     (VDP_CTRL),a
                ld      a,0x1B | 0x40
                out     (VDP_CTRL),a
                ld      a,0xD0
                out     (VDP_DATA),a
                ret

; Graphics II, display off until the VRAM is clear; names $1800, colours
; $2000, patterns $0000, sprite attributes $1B00, sprite patterns $3800,
; backdrop black
vdp_regs:       DB      0x02,0x80, 0x80,0x81, 0x06,0x82, 0xFF,0x83
                DB      0x03,0x84, 0x36,0x85, 0x07,0x86, 0x01,0x87

                ASSERT  $ <= LIST                ; (the kernel below its list)
                SAVEBIN "gbkernel.bin",0x8000,0x4000
