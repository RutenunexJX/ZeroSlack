module ordinary(input logic clk, rst_n, go);
    typedef enum logic { IDLE, RUN } state_t;
    state_t cs, ns;
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) cs <= IDLE;
        else cs <= ns;
    end
    always_comb begin
        ns = cs;
        case (cs)
            IDLE: if (go) ns = RUN;
            RUN: ns = IDLE;
        endcase
    end
endmodule
