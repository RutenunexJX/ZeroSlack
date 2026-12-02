module conditional(input logic clk, rst_n, en, ready);
    typedef enum logic { IDLE, RUN } state_t;
    state_t cs;
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) cs <= IDLE;
        else if ((cs == IDLE) && (en || ready)) cs <= RUN;
        else if (RUN == cs) cs <= IDLE;
    end
endmodule

