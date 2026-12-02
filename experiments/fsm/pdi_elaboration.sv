module fsm_review_pdi;
    pdi_uc_bus_interface #(
        .CLK_PDI_EXT_PS(10000),
        .PDI_USERMODE_WIDTH(16),
        .PDI_BUS_ID_WIDTH(4),
        .MAX_READ_BURST_LENGTH(4),
        .MAX_WRITE_BURST_LENGTH(4),
        .PDI_INDEX(0)
    ) instance_under_review();
endmodule

