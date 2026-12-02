module single(input logic clk, rst_n, go, input logic [1:0] incoming);
    typedef enum logic [1:0] { IDLE, RUN, DONE } state_t;
    state_t cs;
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) cs <= IDLE;
        else begin
            case (cs)
                IDLE: if (go) cs <= RUN;
                RUN: cs <= go ? DONE : state_t'(incoming);
                DONE: cs <= IDLE;
            endcase
        end
    end
endmodule
