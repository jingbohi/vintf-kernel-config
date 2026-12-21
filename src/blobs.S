    .section .rodata
    .balign 64

    .global vintf_xml_3_start
    .type vintf_xml_3_start, %object
vintf_xml_3_start:
    .incbin "xml/compatibility_matrix.3.xml"
    .global vintf_xml_3_end
    .type vintf_xml_3_end, %object
vintf_xml_3_end:

    .balign 64
    .global vintf_xml_4_start
    .type vintf_xml_4_start, %object
vintf_xml_4_start:
    .incbin "xml/compatibility_matrix.4.xml"
    .global vintf_xml_4_end
    .type vintf_xml_4_end, %object
vintf_xml_4_end:

    .balign 64
    .global vintf_xml_5_start
    .type vintf_xml_5_start, %object
vintf_xml_5_start:
    .incbin "xml/compatibility_matrix.5.xml"
    .global vintf_xml_5_end
    .type vintf_xml_5_end, %object
vintf_xml_5_end:

    .balign 64
    .global vintf_xml_6_start
    .type vintf_xml_6_start, %object
vintf_xml_6_start:
    .incbin "xml/compatibility_matrix.6.xml"
    .global vintf_xml_6_end
    .type vintf_xml_6_end, %object
vintf_xml_6_end:

    .balign 64
    .global vintf_xml_7_start
    .type vintf_xml_7_start, %object
vintf_xml_7_start:
    .incbin "xml/compatibility_matrix.7.xml"
    .global vintf_xml_7_end
    .type vintf_xml_7_end, %object
vintf_xml_7_end:

    .section .note.GNU-stack,"",%progbits
