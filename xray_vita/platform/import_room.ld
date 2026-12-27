/* vita-elf-create puts the import tables between the code and the data. Data starts at
   the next 64 KB boundary, which can leave too little room: keep at least 16 KB. */
SECTIONS
{
  . = . + 0x4000;
}
INSERT AFTER .eh_frame;
