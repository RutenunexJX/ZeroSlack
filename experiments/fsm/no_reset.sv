module no_reset(input logic clk, en);
    typedef enum logic { FIRST, LAST } state_t;
    state_t cs;
    always_ff @(posedge clk) case (cs)
        FIRST: if (en) cs <= LAST;
        LAST: cs <= FIRST;
    endcase
endmodule

