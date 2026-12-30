# Accepted differences

Tests compare PS3NX2 with other implementations. Where a comparison allows a difference, this page says how large it is, why, and on which side the error lies. Everything else must match bit for bit.

| Comparison | Allowed | Reason | Verdict |
| --- | --- | --- | --- |
| SPU `fma`, `fms`, `fnms`, against RPCS3's interpreter | 1 unit in the last place of the larger operand, 461 cases | The architecture fuses the operation. That interpreter rounds the product first | PS3NX2 follows the architecture |
| SPU double precision (`dfa`, `dfm`, `dfma`, `frds` and relatives), against RPCS3's interpreter | 1 unit in the last place, 1,648 cases | That interpreter truncates everything. PS3NX2 uses the rounding mode of FPSCR, to nearest at the start of a program | PS3NX2 follows the architecture |
| SPU `fi` | 1 unit in the last place, 42 cases | Interpolation done in fixed point here, in floating point there | Open: the exact result of the hardware is not documented to the last bit |
| SPU `fm` | Nothing any more | Until alpha.16 a product that vanished could be −0 (57 cases). RPCS3 clears the sign on purpose | **Was an error of PS3NX2, fixed in alpha.17** |
| PPU estimates (`fres`, `frsqrte`, `vrefp`, `vrsqrtefp`, `vexptefp`, `vlogefp`) | Not compared | The manuals give an error bound, not a value, and QEMU's processor uses other tables. PS3NX2 returns the value of the host mathematics | A title that hashes these results would differ from a console |
| PPU division by zero and overflowed division | Destination not compared | Undefined by the architecture | Implementation defined |
| FPSCR exception and class bits | Not compared | PS3NX2 keeps the rounding mode only | **Emulation gap**, listed as pending |
| Condition register after a fault or at the end of a budget inside a translated region | Not compared | Regions write condition fields when they are needed. An exit through a fault may leave an unused field old | Not visible to a title: such an exit ends the run |
| Software and GPU picture, 159 fixed-function states and 97 textures | At most 2 of 255 per channel, at most 0.09 % of pixels in the scenes | Rasterization rules at shared edges and filtering precision (8 bits of fraction in GPUs) | Both within what the hardware specification of a GPU allows; neither is measured against a PS3 |
| Random programs on the GPU | 2 of 150 fragment and 1 of 150 vertex programs differ beyond 2 of 255, some pixels completely | The first difference of each has not been isolated. Random programs feed infinities and NaN into later instructions, where drivers are free to differ | **Open.** The software result is the reference |
| Texture level of detail | GPU and software may choose a different level near the border between two | Derivatives are estimated differently | Implementation defined |
| Laboratories that read the screen back | 2 of 255 | 8-bit rounding after several half precision operations | Same bound as above |
| Audio time stamps | 30 ms below, 60 ms above the ideal over 1.6 s | Scheduling of the computer that runs the test | Test noise. The clock itself drifts less than 0.01 % |

A picture that agrees under Vulkan proves the translation to SPIR-V and the state mapping. It does **not** prove the Drako3D backend: that driver has its own compiler, memory model and presentation, and none of it has run on hardware yet.
